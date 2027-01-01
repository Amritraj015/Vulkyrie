module;

#include "vulkyrie_macros.hpp"

#if defined(VE_PLATFORM_LINUX)
#include <pthread.h>
#include <sched.h>
#elif defined(VE_PLATFORM_WINDOWS)
#include <windows.h>
#endif

module vulkyrie.jobs.job_system;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.debug.profiler;

namespace Vulkyrie {

    namespace {

        /** @brief The maximum number of worker threads. A search for work looks at every queue, so its cost grows with
         * the number of workers. */
        constexpr u32 MAX_WORKER_THREADS = 128;

        /** @brief How many times a worker searches for work without success, yielding in between, before it goes to
         * sleep. */
        constexpr u32 SPIN_ROUNDS_BEFORE_SLEEP = 64;

        /** @brief A mask for the lower half of a packed {generation, index} pair. */
        constexpr u64 LOW_32_BITS = 0xFFFFFFFFULL;

        /** @brief How long an exhausted pool may go without any progress before the process aborts. Jobs that were
         * created but never scheduled can't run, so they never free their slots and edges. Without this limit, a thread
         * could wait for them forever (see AcquireSlot). */
        constexpr std::chrono::seconds EXHAUSTION_STALL_TIMEOUT{ 5 };

        /** @brief Measures how long an exhausted pool has made no progress, and aborts with an error message after the
         * timeout. Without it, the program would hang silently. */
        class ExhaustionStallGuard {
        public:
            /** @brief Call this when the pool made progress, or when it still could. It resets the timeout. */
            VE_INLINE void OnProgress() {
                _stalled = false;
            }

            /** @brief Call this after each failed attempt to free something in the pool. The first call only starts the
             * clock. The process aborts once `EXHAUSTION_STALL_TIMEOUT` has passed without a call of `OnProgress`, so a
             * short exhaustion never counts as a stall.
             * @param poolName The name of the exhausted pool, for the error message.
             */
            void OnNoProgress(const char *poolName) {
                const auto now = std::chrono::steady_clock::now();

                if (!_stalled) {
                    _stalled = true;
                    _stallStart = now;
                    return;
                }

                if (now - _stallStart >= EXHAUSTION_STALL_TIMEOUT) {
                    // The message says what was observed and doesn't guess a cause. At this point, the pool was
                    // exhausted for the whole timeout, and no job was queued or running anywhere, so nothing could have
                    // freed a slot or an edge.
                    VFATAL("JobSystem: {} exhausted and no job was dispatched (queued or executing) for {} seconds - "
                           "nothing can drain the pool (jobs were created but never scheduled, or the pool is smaller "
                           "than the graph being built). Raise the pool size in JobSystemConfig or schedule the graph "
                           "as it is built. Aborting to prevent livelock.",
                           poolName,
                           EXHAUSTION_STALL_TIMEOUT.count());
                    std::abort();
                }
            }

        private:
            bool _stalled = false;
            std::chrono::steady_clock::time_point _stallStart{};
        };

        /** @brief An entry in a successor list. All edges come from one preallocated pool. While an edge is unused,
         * `Next` links it into the free list. */
        struct JobEdge {
        public:
            /** @brief The packed handle of the dependent job. It is written before the CAS on the predecessor's
             * `FirstEdge` publishes the edge, and only read after that head was acquired, so there is no data race. */
            u64 PackedSuccessor = 0;

            /** @brief The next edge in the successor list or in the free list. */
            std::atomic<u32> Next{ INVALID_JOB_EDGE };
        };

        /** @brief Everything that the running job system owns. `Initialize` creates it and `Shutdown` destroys it. It
         * is published through an atomic pointer, so that several threads may safely use the job system before
         * `Initialize`. */
        struct JobSystemState {
        public:
            JobSystemConfig Config;
            /** @brief @brief Whether this is the instance without workers that is created on first use. `Initialize`
             * may replace it. */
            bool Implicit = false;

            u32 MaxJobs = 0;
            u64 JobIndexMask = 0;
            u32 MaxEdges = 0;
            /** @brief @brief The number of workers plus one, because queue 0 belongs to the main thread. */
            u32 QueueCount = 1;

            Scope<Job[]> Jobs;
            Scope<JobEdge[]> Edges;
            std::vector<Scope<JobQueue>> Queues;
            std::vector<std::jthread> Workers;

            /** @brief Counts up to find the next job slot to claim. `JobIndexMask` wraps it around.
             *
             * Every job changes the counters from here on, while searching workers keep reading the members above. The
             * alignment therefore separates the two groups. It is two cache lines wide, because CPUs load cache lines
             * in pairs. */
            alignas(2 * VE_CACHE_LINE_SIZE) std::atomic<u64> NextJobSlot{ 0 };

            /** @brief Counts up to find the next edge that was never used. Edges that were used before come from the
             * free list. */
            std::atomic<u64> NextEdge{ 0 };

            /** @brief The head of the free list of edges, which is a Treiber stack. It is packed as {tag:32, index:32},
             * and the tag prevents the ABA problem. */
            std::atomic<u64> EdgeFreeListHead{ PackEdgeHead(0, INVALID_JOB_EDGE) };

            /** @brief Idle workers sleep on this counter. Every push increases it and wakes a worker. A worker only
             * goes to sleep if the value hasn't changed since it last looked, so it can never miss a wakeup. The
             * alignment separates it from the counters above. */
            alignas(2 * VE_CACHE_LINE_SIZE) std::atomic<u32> WorkSignal{ 0 };
        };

        /** @brief The current state. It is atomic, so that any thread can safely check whether it exists. */
        std::atomic<JobSystemState *> gState{ nullptr };

        /** @brief Lets only one thread at a time create or destroy the state. */
        std::mutex gLifecycleMutex;

        /** @brief The queue index of the calling thread: 0 for the main thread, 1 to N for workers, and -1 for any
         * other thread. */
        thread_local i32 tQueueIndex = -1;

        /** @brief The state of this thread's xorshift32 generator, which picks the queue to steal from. */
        thread_local u32 tStealSeed = 0;

        /** @brief How many jobs are currently running on this thread's stack. There can be several, because a waiting
         * job runs other jobs, and because finishing a job can run its successors inline. The stall check subtracts
         * this number, so a thread that is blocked inside its own job never mistakes that job for progress. */
        thread_local u32 tExecutingDepth = 0;

        /** @brief Returns this thread's next xorshift32 value, which picks the queue to steal from.
         *
         * The seed comes from the thread id, so every thread starts its search at a different queue. Otherwise, all
         * idle workers would try queue 0 first. The seed is always odd. Xorshift never turns a non-zero state into
         * zero, so the generator can't get stuck there.
         * @returns A pseudo-random value that is never zero. The caller reduces it modulo the number of queues.
         */
        [[nodiscard]] u32 NextStealRandom() {
            u32 x = tStealSeed;

            if (0 == x) {
                x = static_cast<u32>(std::hash<std::thread::id>{}(std::this_thread::get_id()) & LOW_32_BITS) | 1U;
            }

            x ^= x << 13U;
            x ^= x >> 17U;
            x ^= x << 5U;
            tStealSeed = x;

            return x;
        }

        /** @brief Packs a handle into the single `u64` that queues and edges store, as `{generation:32, index:32}`. A
         * queue slot can then be written with one relaxed atomic store. The generation is included, so that a job can
         * be checked against its slot before it runs.
         * @param handle The handle to pack.
         * @returns The packed pair. `& JobIndexMask` returns the index, and `>> 32` returns the generation.
         */
        [[nodiscard]] VE_INLINE u64 PackJobHandle(const JobHandle &handle) {
            return (static_cast<u64>(handle.Generation) << 32U) | (static_cast<u64>(handle.Index) & LOW_32_BITS);
        }

        /** @brief Declared here because finishing a job can run other jobs: `ExecutePackedJob` calls `FinishJob`, which
         * calls `OnJobReady`, which may call `ExecutePackedJob` again. */
        void ExecutePackedJob(JobSystemState &state, u64 packedHandle);

        /** @brief Puts an unused edge back on the free list. */
        void FreeEdge(JobSystemState &state, u32 edgeIndex) {
            u64 head = state.EdgeFreeListHead.load(std::memory_order_relaxed);

            for (;;) {
                state.Edges[edgeIndex].Next.store(static_cast<u32>(head & LOW_32_BITS), std::memory_order_relaxed);
                const u64 newHead = (((head >> 32U) + 1U) << 32U) | static_cast<u64>(edgeIndex);

                if (state.EdgeFreeListHead.compare_exchange_weak(head, newHead, std::memory_order_release, std::memory_order_relaxed)) {
                    return;
                }
            }
        }

        /** @brief Runs one job. It looks in the thread's own queue first, and then tries to steal from the others,
         * starting at a random one.
         * @returns False if no queue had work. */
        bool AssistOne(JobSystemState &state) {
            const i32 own = tQueueIndex;

            if (own >= 0 && static_cast<u32>(own) < state.QueueCount) {
                if (const auto handle = state.Queues[static_cast<std::size_t>(own)]->TryPop()) {
                    ExecutePackedJob(state, *handle);

                    return true;
                }
            }

            const u32 queueCount = state.QueueCount;
            const u32 start = NextStealRandom() % queueCount;

            for (u32 i = 0; i < queueCount; ++i) {
                const u32 victim = (start + i) % queueCount;

                if (own >= 0 && victim == static_cast<u32>(own)) {
                    continue;
                }

                if (const auto handle = state.Queues[victim]->TrySteal()) {
                    ExecutePackedJob(state, *handle);
                    return true;
                }
            }

            return false;
        }

        /** @brief Returns whether a job that isn't on this thread's own stack is queued or running. Such a job will
         * free its slot when it finishes, so waiting for it makes sense. A failed `AssistOne` doesn't rule this out,
         * because it only shows that this thread found no work.
         *
         * A job counts as dispatched if it isn't finished and its pending count is 0. A job that was created but not
         * scheduled still has the extra count from `Create`, so it can't run. If the pool is full and nothing is
         * dispatched, no job can ever finish, and so no other job can ever become ready. If that stays true for the
         * whole timeout, the stall is permanent.
         *
         * The number of dispatched jobs is compared with `tExecutingDepth` and not with zero, because every job on the
         * calling thread's stack is itself dispatched and unfinished. Otherwise, a job that exhausts the pool from
         * inside its own body would count itself as progress forever, and the check would never trigger.
         *
         * There are two known blind spots. They are accepted, because a hang that can be examined in a debugger is
         * better than aborting a program that may be healthy:
         * - A job that is deadlocked inside `Wait` stays dispatched forever, so the check never triggers. This also
         *   affects the checks of other threads, because their depth doesn't include that job.
         * - For the edge pool, a dispatched job without successors also prevents the check from triggering, although it
         *   never frees an edge. */
        [[nodiscard]] bool AnyJobDispatchedElsewhere(const JobSystemState &state) {
            u32 dispatched = 0;

            for (u32 i = 0; i < state.MaxJobs; ++i) {
                const Job &job = state.Jobs[i];

                if (!job.Finished.load(std::memory_order_acquire) && job.PendingDependencies.load(std::memory_order_relaxed) == 0) {
                    if (++dispatched > tExecutingDepth) {
                        return true;
                    }
                }
            }

            return false;
        }

        /** @brief Takes an edge from the free list, or the next one that was never used. If the pool is exhausted, the
         * thread runs other jobs, which frees edges, until one is available. Debug builds also report the exhaustion.
         */
        [[nodiscard]] u32 AllocateEdge(JobSystemState &state) {
            ExhaustionStallGuard stallGuard;

            for (;;) {
                u64 head = state.EdgeFreeListHead.load(std::memory_order_acquire);

                while (static_cast<u32>(head & LOW_32_BITS) != INVALID_JOB_EDGE) {
                    const auto edgeIndex = static_cast<u32>(head & LOW_32_BITS);
                    const u32 next = state.Edges[edgeIndex].Next.load(std::memory_order_relaxed);
                    const u64 newHead = (((head >> 32U) + 1U) << 32U) | static_cast<u64>(next);
                    if (state.EdgeFreeListHead.compare_exchange_weak(head, newHead, std::memory_order_acq_rel, std::memory_order_acquire)) {
                        return edgeIndex;
                    }
                }

                const u64 fresh = state.NextEdge.fetch_add(1, std::memory_order_relaxed);

                if (fresh < state.MaxEdges) {
                    return static_cast<u32>(fresh);
                }

                state.NextEdge.store(state.MaxEdges, std::memory_order_relaxed);

                // An edge is only freed when its predecessor finishes and walks its successor list. So, as with the job
                // pool, edges of predecessors that were never scheduled stay in use. As long as a job is dispatched
                // elsewhere, edges may still be freed. The process therefore only aborts if nothing was dispatched
                // outside of this thread's own stack for the whole timeout. AnyJobDispatchedElsewhere describes the
                // accepted blind spot of this check.
                VASSERT(false, "Job edge pool exhausted ({} edges) - raise JobSystemConfig::MaxEdges.", state.MaxEdges);

                const bool assisted = AssistOne(state);

                if (assisted || AnyJobDispatchedElsewhere(state)) {
                    stallGuard.OnProgress();
                } else {
                    stallGuard.OnNoProgress("dependency-edge pool (MaxEdges)");
                }

                if (!assisted) {
                    std::this_thread::yield();
                }
            }
        }

        /** @brief Increases the counter that idle workers sleep on, and wakes one of them. */
        VE_INLINE void WakeOne(JobSystemState &state) {
            state.WorkSignal.fetch_add(1, std::memory_order_release);
            state.WorkSignal.notify_one();
        }

        /** @brief Starts a job whose dependencies are all finished. Normally, it goes into the calling thread's own
         * queue. It runs inline instead if there are no workers, if the calling thread doesn't belong to the job
         * system, or if the queue is full. Without workers, this always runs the jobs in the same topological order.
         *
         * Running inline recurses once for each link in a chain of dependencies (FinishJob -> OnJobReady ->
         * ExecutePackedJob). One level takes about 48 bytes of stack at -O2 and 288 at -O0, so an 8 MiB stack is enough
         * for chains of roughly 100,000 jobs. If graphs ever get deeper than that, replace the recursion with an
         * explicit work list. */
        void OnJobReady(JobSystemState &state, u64 packedHandle) {
            if (state.Workers.empty()) {
                ExecutePackedJob(state, packedHandle);
                return;
            }

            const i32 own = tQueueIndex;

            if (own >= 0 && static_cast<u32>(own) < state.QueueCount && state.Queues[static_cast<std::size_t>(own)]->TryPush(packedHandle)) {
                WakeOne(state);
                return;
            }

            ExecutePackedJob(state, packedHandle);
        }

        /** @brief Finishes a job. It closes the successor list, marks the job as finished, which frees its slot, and
         * then removes one pending dependency from each successor. A successor whose count reaches zero is started.
         * This is the whole scheduler, and it needs no central lock. */
        void FinishJob(JobSystemState &state, Job &job) {
            const u32 generation = job.Generation.load(std::memory_order_relaxed);
            const u64 closedHead = job.FirstEdge.exchange(PackEdgeHead(generation, JOB_EDGE_LIST_CLOSED), std::memory_order_acq_rel);
            job.Finished.store(true, std::memory_order_release);

            u32 edgeIndex = static_cast<u32>(closedHead & LOW_32_BITS);

            // If the head is already closed, this job was finished twice. That can only happen if a caller broke a
            // rule, for example by calling AddDependency after the successor was dispatched. Without this check in the
            // loop, the marker would be used as a pool index and read far out of bounds.
            VASSERT(edgeIndex != JOB_EDGE_LIST_CLOSED, "FinishJob on an already-finished job - the job ran twice.");

            while (edgeIndex != INVALID_JOB_EDGE && edgeIndex != JOB_EDGE_LIST_CLOSED) {
                JobEdge &edge = state.Edges[edgeIndex];
                const u32 next = edge.Next.load(std::memory_order_relaxed);
                const u64 successor = edge.PackedSuccessor;
                FreeEdge(state, edgeIndex);

                Job &successorJob = state.Jobs[successor & state.JobIndexMask];

                // This edge holds a pending count on the successor, so its slot can't be reused as long as callers
                // follow the rules, and the generation always matches. If it doesn't match, skip the edge. Otherwise,
                // this would corrupt the scheduling state of an unrelated job.
                if (successorJob.Generation.load(std::memory_order_relaxed) == static_cast<u32>(successor >> 32U)) {
                    if (successorJob.PendingDependencies.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                        OnJobReady(state, successor);
                    }
                } else {
                    VASSERT(false, "FinishJob: stale successor edge - AddDependency contract was violated upstream.");
                }

                edgeIndex = next;
            }
        }

        /** @brief Runs one dispatched job to the end. This is the only place that runs the body of a job. It checks the
         * handle against the slot, calls the payload under the memory tag of the thread that created the job, and
         * destroys the captures. Then it finishes the job, which frees the slot and releases its successors.
         * @param state The state object of the job system.
         * @param packedHandle The job to run, from `PackJobHandle`.
         */
        void ExecutePackedJob(JobSystemState &state, u64 packedHandle) {
            Job &job = state.Jobs[packedHandle & state.JobIndexMask];

            // A dispatched job can't be stale, because its slot can't be reused before it finishes. If the generations
            // differ, a caller broke a rule, for example by dispatching a job twice. Skip the job, because running it
            // would start an unrelated job too early.
            if (job.Generation.load(std::memory_order_relaxed) != static_cast<u32>(packedHandle >> 32U)) {
                VASSERT(false, "Executing a stale job handle - skipping (upstream scheduling contract violation).");
                return;
            }

            ++tExecutingDepth;

            {
                // Use the memory tag of the thread that created the job, so that allocations made here count for the
                // right subsystem instead of Untagged.
                MemoryScope memoryScope(job.Tag);
                VE_PROFILE_SCOPE("Job");
                job.Invoke(job.Payload);
            }

            if (nullptr != job.Destroy) {
                job.Destroy(job.Payload);
            }

            // Decrement the depth before FinishJob. Once the job is marked as finished, it no longer counts as
            // dispatched. If the depth still included it at that moment, the stall check would see too few other jobs
            // and might abort by mistake. With this order, the job briefly counts as dispatched but not as part of the
            // depth, which only makes the check wait longer.
            --tExecutingDepth;

            FinishJob(state, job);
        }

        /** @brief Returns whether any queue seems to have work for an idle worker. The answer is approximate, because
         * it uses `LooksEmpty`. That is fine, because it only saves a worker from going to sleep for no reason. The
         * counter that workers sleep on is what prevents a missed wakeup.
         * @param state The state object of the job system.
         * @returns True if any queue looked non-empty.
         */
        [[nodiscard]] bool HasPendingWork(JobSystemState &state) {
            for (u32 i = 0; i < state.QueueCount; ++i) {
                if (!state.Queues[i]->LooksEmpty()) {
                    return true;
                }
            }

            return false;
        }

        /** @brief Puts the worker to sleep until the wakeup counter changes. The counter is read before the last look
         * at the queues, and every push changes it after adding its job, so no wakeup can be missed. A stop request
         * changes it as well, so shutdown never hangs here. */
        void IdleWait(JobSystemState &state, const std::stop_token &stopToken) {
            const u32 seen = state.WorkSignal.load(std::memory_order_acquire);

            if (HasPendingWork(state) || stopToken.stop_requested()) {
                return;
            }

            std::stop_callback wakeOnStop(stopToken, [&state] {
                state.WorkSignal.fetch_add(1, std::memory_order_release);
                state.WorkSignal.notify_all();
            });

            state.WorkSignal.wait(seen, std::memory_order_acquire);
        }

        /** @brief Pins the calling worker to one core, so that its deque and the data of its jobs stay in that core's
         * caches.
         *
         * If there are more workers than cores, some workers share a core. If pinning fails, this only logs a warning,
         * because containers and cgroups often restrict which cores a process may use. On platforms without an affinity
         * API, workers aren't pinned.
         * @param core The core to pin to, modulo the number of cores.
         */
        void PinCurrentThreadToCore(u32 core) {
            const u32 coreCount = std::max(std::thread::hardware_concurrency(), 1U);

#if defined(VE_PLATFORM_LINUX)
            cpu_set_t cpuSet;
            CPU_ZERO(&cpuSet);
            CPU_SET(static_cast<std::size_t>(core % coreCount), &cpuSet);
            if (pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuSet) != 0) {
                VWARN("JobSystem: failed to pin worker to core {}.", core % coreCount);
            }
#elif defined(VE_PLATFORM_WINDOWS)
            const u32 maskBits = static_cast<u32>(sizeof(DWORD_PTR) * 8U);
            const DWORD_PTR mask = DWORD_PTR{ 1 } << (core % std::min(coreCount, maskBits));
            if (SetThreadAffinityMask(GetCurrentThread(), mask) == 0) {
                VWARN("JobSystem: failed to pin worker to core {}.", core % coreCount);
            }
#else
            (void)core;
            (void)coreCount;
#endif
        }

        /** @brief Names the calling worker `VlkyJob<index>`, so that a debugger can show it. The name is only for
         * diagnosis, so a failure is ignored without a warning. Without an API for this, the thread keeps its default
         * name.
         * @param workerIndex The worker's queue index, which ends the name. */
        void NameCurrentThread(u32 workerIndex) {
#if defined(VE_PLATFORM_LINUX)

            // pthread allows 16 bytes for the name, including the NUL at the end. The buffer starts filled with zeros
            // and at most 15 characters are written, so the name always ends with a NUL.
            std::array<char, 16> name{};
            std::format_to_n(name.data(), static_cast<std::ptrdiff_t>(name.size() - 1U), "VlkyJob{}", workerIndex);
            pthread_setname_np(pthread_self(), name.data());

#elif defined(VE_PLATFORM_WINDOWS) && defined(NTDDI_VERSION) && defined(NTDDI_WIN10_RS1) && (NTDDI_VERSION >= NTDDI_WIN10_RS1)

            // Windows has no length limit. The fixed buffer avoids a heap allocation, as in the Linux branch.
            // MAX_WORKER_THREADS is 128, so even "VlkyJob128" fits.
            std::array<wchar_t, 16> name{};
            std::format_to_n(name.data(), static_cast<std::ptrdiff_t>(name.size() - 1U), L"VlkyJob{}", workerIndex);
            SetThreadDescription(GetCurrentThread(), name.data());

#endif
        }

        /** @brief The main function of a worker thread. It takes its queue index, names the thread and pins it if that
         * is enabled. Then it runs any job it finds in any queue.
         *
         * If it finds none, it yields and searches again for `SPIN_ROUNDS_BEFORE_SLEEP` rounds, so it reacts quickly to
         * short bursts of work. After that, it sleeps until there is new work, so an idle worker costs nothing. The
         * thread ends when `DestroyState` requests a stop.
         * @param stopToken Tells the worker to stop at shutdown.
         * @param workerIndex The worker's queue index, from 1 to N. Index 0 belongs to the main thread.
         */
        void WorkerMain(const std::stop_token &stopToken, u32 workerIndex) {
            JobSystemState &state = *gState.load(std::memory_order_acquire);

            tQueueIndex = static_cast<i32>(workerIndex);
            NameCurrentThread(workerIndex);

            if (state.Config.PinToCores) {
                PinCurrentThreadToCore(workerIndex);
            }

            u32 failedRounds = 0;

            while (!stopToken.stop_requested()) {
                if (AssistOne(state)) {
                    failedRounds = 0;
                    continue;
                }

                if (++failedRounds < SPIN_ROUNDS_BEFORE_SLEEP) {
                    std::this_thread::yield();
                    continue;
                }

                IdleWait(state, stopToken);
                failedRounds = 0;
            }
        }

        /** @brief Creates and publishes a new state, and then starts the workers. The caller must hold the lifecycle
         * mutex. */
        void CreateState(const JobSystemConfig &config, u32 workerCount, bool implicit) {
            // The pools belong to the engine itself, so count them as Core, whatever scope the caller is in.
            VE_MEMORY_SCOPE(MemoryTag::Core);

            auto *state = new JobSystemState();
            state->Config = config;
            state->Implicit = implicit;
            state->MaxJobs = std::bit_ceil(std::max(config.MaxJobs, 2U));
            state->JobIndexMask = static_cast<u64>(state->MaxJobs) - 1U;
            state->MaxEdges = std::max(config.MaxEdges, 1U);
            state->QueueCount = workerCount + 1U;

            // state->Jobs = Scope<Job[]>(new Job[state->MaxJobs]);
            // state->Edges = Scope<JobEdge[]>(new JobEdge[state->MaxEdges]);

            state->Jobs = CreateScope<Job[]>(state->MaxJobs);
            state->Edges = CreateScope<JobEdge[]>(state->MaxEdges);

            state->Queues.reserve(state->QueueCount);

            for (u32 i = 0; i < state->QueueCount; ++i) {
                // Each queue has room for the whole pool, so TryPush can only fail because of a bug.
                state->Queues.push_back(CreateScope<JobQueue>(static_cast<std::size_t>(state->MaxJobs)));
            }

            // The thread that creates the state owns queue 0.
            tQueueIndex = 0;

            gState.store(state, std::memory_order_release);

            state->Workers.reserve(workerCount);

            for (u32 i = 1; i <= workerCount; ++i) {
                state->Workers.emplace_back([i](const std::stop_token &stopToken) { WorkerMain(stopToken, i); });
            }
        }

        /** @brief Stops and joins the workers, asserts that no job is left, and frees the state. The caller must hold
         * the lifecycle mutex. */
        void DestroyState() {
            JobSystemState *state = gState.load(std::memory_order_acquire);

            if (nullptr == state) {
                return;
            }

            for (std::jthread &worker : state->Workers) {
                worker.request_stop();
            }

            state->WorkSignal.fetch_add(1, std::memory_order_release);
            state->WorkSignal.notify_all();

            for (std::jthread &worker : state->Workers) {
                worker.join();
            }

            state->Workers.clear();

#if defined(VE_DEBUG)
            for (u32 i = 0; i < state->MaxJobs; ++i) {
                VASSERT(state->Jobs[i].Finished.load(std::memory_order_acquire),
                        "JobSystem::Shutdown with unfinished job in slot {} - a created job was never scheduled or never waited on.",
                        i);
            }
#endif

            gState.store(nullptr, std::memory_order_release);
            delete state;
            tQueueIndex = -1;
        }

        /** @brief Creates an instance without workers if the job system is used before `Initialize`. Jobs then run
         * synchronously instead of crashing the program, and no thread ever starts without an explicit `Initialize`. */
        JobSystemState &EnsureState() {
            if (JobSystemState *state = gState.load(std::memory_order_acquire)) {
                return *state;
            }

            const std::lock_guard<std::mutex> lock(gLifecycleMutex);

            if (JobSystemState *state = gState.load(std::memory_order_acquire)) {
                return *state;
            }

            CreateState(JobSystemConfig{}, 0, true);

            return *gState.load(std::memory_order_acquire);
        }

        /** @brief Checks a handle against the pool.
         * @returns The slot, or nullptr if the handle is invalid or stale. */
        [[nodiscard]] Job *ResolveJob(JobSystemState &state, const JobHandle &handle) {
            if (!handle.IsValid() || handle.Index >= state.MaxJobs) {
                return nullptr;
            }

            Job &job = state.Jobs[handle.Index];

            if (job.Generation.load(std::memory_order_acquire) != handle.Generation) {
                return nullptr;
            }

            return &job;
        }

    } // namespace

    StatusCode JobSystem::Initialize(const JobSystemConfig &config) {
        const std::lock_guard<std::mutex> lock(gLifecycleMutex);

        if (JobSystemState *state = gState.load(std::memory_order_acquire)) {
            if (!state->Implicit) {
                VWARN("JobSystem::Initialize called while already initialized - call Shutdown first.");
                return StatusCode::JobSystemAlreadyInitialized;
            }

            // An instance that was only created on first use is replaced without a message.
            DestroyState();
        }

        u32 workerCount = config.WorkerCount;

        if (0 == workerCount) {
            workerCount = std::max(std::thread::hardware_concurrency(), 1U) - 1U;
        }

        workerCount = std::min(workerCount, MAX_WORKER_THREADS);

        CreateState(config, workerCount, false);

#if VE_LOG_LEVEL >= VULKYRIE_INFO_LEVEL_LOG
        const JobSystemState &state = *gState.load(std::memory_order_acquire);
        VINFO("Job system initialized: {} worker thread(s) + main, {} job slots, {} dependency edges.", workerCount, state.MaxJobs, state.MaxEdges);
#endif

        return StatusCode::Successful;
    }

    void JobSystem::Shutdown() {
        const std::lock_guard<std::mutex> lock(gLifecycleMutex);
        DestroyState();

        VINFO("Job system shutdown successfully.");
    }

    bool JobSystem::IsInitialized() {
        return gState.load(std::memory_order_acquire) != nullptr;
    }

    u32 JobSystem::WorkerCount() {
        const JobSystemState *state = gState.load(std::memory_order_acquire);
        return nullptr != state ? state->QueueCount : 1U;
    }

    u32 JobSystem::CurrentWorkerIndex() {
        return tQueueIndex >= 0 ? static_cast<u32>(tQueueIndex) : INVALID_WORKER_INDEX;
    }

    JobHandle JobSystem::AcquireSlot() {
        JobSystemState &state = EnsureState();

        ExhaustionStallGuard stallGuard;
        for (;;) {
            for (u32 attempt = 0; attempt < state.MaxJobs; ++attempt) {
                const u64 cursor = state.NextJobSlot.fetch_add(1, std::memory_order_relaxed);
                const auto index = static_cast<std::size_t>(cursor & state.JobIndexMask);
                Job &job = state.Jobs[index];

                bool expected = true;

                if (!job.Finished.compare_exchange_strong(expected, false, std::memory_order_acquire, std::memory_order_relaxed)) {
                    continue;
                }

                const u32 generation = job.Generation.fetch_add(1, std::memory_order_relaxed) + 1U;
                // `Schedule` removes this count.
                job.PendingDependencies.store(1, std::memory_order_relaxed);
                job.FirstEdge.store(PackEdgeHead(generation, INVALID_JOB_EDGE), std::memory_order_relaxed);
                job.Tag = CurrentMemoryTag();
                job.Invoke = nullptr;
                job.Destroy = nullptr;

                return JobHandle{ index, generation };
            }

            // Every slot is in use by an unfinished job, so the pool is too small for the workload. Debug builds report
            // this. Release builds run other jobs to free slots, and then try again.
            //
            // Only dispatched jobs can free slots. A job that was created but not scheduled can't run, so code that
            // creates a whole graph before it schedules any of it needs a MaxJobs that fits the whole graph.
            //
            // If all jobs are running on other threads, the pool is healthy, because those jobs will finish. That is
            // why AnyJobDispatchedElsewhere decides whether there is progress, and not this thread's failed assist. The
            // process only aborts if nothing was dispatched outside of this thread's own stack for the whole timeout.
            VASSERT(false, "Job pool exhausted ({} slots) - raise JobSystemConfig::MaxJobs.", state.MaxJobs);

            const bool assisted = AssistOne(state);

            if (assisted || AnyJobDispatchedElsewhere(state)) {
                stallGuard.OnProgress();
            } else {
                stallGuard.OnNoProgress("job pool (MaxJobs)");
            }

            if (!assisted) {
                std::this_thread::yield();
            }
        }
    }

    Job &JobSystem::ResolveClaimedJob(JobHandle handle) {
        return gState.load(std::memory_order_acquire)->Jobs[handle.Index];
    }

    void JobSystem::AddDependency(JobHandle job, JobHandle dependsOn) {
        JobSystemState *state = gState.load(std::memory_order_acquire);

        if (nullptr == state) {
            return;
        }

        Job *successor = ResolveJob(*state, job);
        VASSERT(nullptr != successor, "AddDependency: successor handle is stale or invalid.");

        if (nullptr == successor) {
            return;
        }

        // A successor that isn't scheduled yet still has the extra count from Create, so its count is at least 1. A
        // count of 0 means that it was already dispatched. Checking Finished instead would miss a successor that is
        // still running. In Release, such a mistake isn't corrected, but the generation checks in FinishJob and
        // ExecutePackedJob, and the check for a closed list in FinishJob, limit the damage.
        VASSERT(successor->PendingDependencies.load(std::memory_order_acquire) >= 1,
                "AddDependency must be called before the successor is scheduled (the successor was already dispatched).");

        Job *predecessor = ResolveJob(*state, dependsOn);

        if (predecessor == nullptr || predecessor->Finished.load(std::memory_order_acquire)) {
            // The dependency has already finished, so there is nothing to record.
            return;
        }

        successor->PendingDependencies.fetch_add(1, std::memory_order_relaxed);

        const u32 edgeIndex = AllocateEdge(*state);
        JobEdge &edge = state->Edges[edgeIndex];
        edge.PackedSuccessor = PackJobHandle(job);

        u64 head = predecessor->FirstEdge.load(std::memory_order_acquire);

        for (;;) {
            // The generation in the head makes this CAS check two more things: that the slot still belongs to the job
            // that the handle refers to, and that its successor list is still open.
            if (static_cast<u32>(head >> 32U) != dependsOn.Generation || static_cast<u32>(head & LOW_32_BITS) == JOB_EDGE_LIST_CLOSED) {
                // The predecessor finished while we prepared the edge, and its slot may already be reused. The
                // dependency is satisfied, so undo our pending increment.
                FreeEdge(*state, edgeIndex);

                if (successor->PendingDependencies.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    OnJobReady(*state, PackJobHandle(job));
                }

                return;
            }

            edge.Next.store(static_cast<u32>(head & LOW_32_BITS), std::memory_order_relaxed);
            const u64 newHead = PackEdgeHead(dependsOn.Generation, edgeIndex);

            if (predecessor->FirstEdge.compare_exchange_weak(head, newHead, std::memory_order_release, std::memory_order_acquire)) {
                return;
            }
        }
    }

    void JobSystem::Schedule(JobHandle job) {
        JobSystemState *state = gState.load(std::memory_order_acquire);

        if (nullptr == state || !job.IsValid()) {
            return;
        }

        Job *slot = ResolveJob(*state, job);
        VASSERT(nullptr != slot, "Schedule: job handle is stale or invalid.");

        if (nullptr == slot) {
            return;
        }

        // Remove the extra count that Create added. Whoever brings the count to zero starts the job.
        if (slot->PendingDependencies.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            OnJobReady(*state, PackJobHandle(job));
        }
    }

    void JobSystem::Wait(JobHandle job) {
        JobSystemState *state = gState.load(std::memory_order_acquire);

        if (nullptr == state) {
            return;
        }

        // Run other jobs instead of blocking. This keeps the thread useful, and makes it safe for a job to wait for
        // another job.
        while (!IsComplete(job)) {
            if (!AssistOne(*state)) {
                std::this_thread::yield();
            }
        }
    }

    bool JobSystem::IsComplete(JobHandle job) {
        JobSystemState *state = gState.load(std::memory_order_acquire);

        if (nullptr == state || !job.IsValid() || job.Index >= state->MaxJobs) {
            return true;
        }

        const Job &slot = state->Jobs[job.Index];

        // Read Finished before Generation. If the generation still matches afterwards, the flag belonged to this job.
        // If it doesn't, the slot was reused, which also proves that this job has finished.
        const bool finished = slot.Finished.load(std::memory_order_acquire);
        const u32 generation = slot.Generation.load(std::memory_order_acquire);

        if (generation != job.Generation) {
            return true;
        }

        return finished;
    }

} // namespace Vulkyrie
