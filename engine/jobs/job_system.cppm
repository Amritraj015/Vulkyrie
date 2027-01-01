export module vulkyrie.jobs.job_system;

import std;
import vulkyrie.jobs.job;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;

// Private: nothing in these is exported.
export import :internal.job_queue;

export namespace Vulkyrie {

    /** @brief What `JobSystem::CurrentWorkerIndex` returns on a thread that the job system doesn't own, which is any
     * thread except the main thread and the workers. */
    inline constexpr u32 INVALID_WORKER_INDEX = ~u32{ 0 };

    /** @brief Configuration for `JobSystem::Initialize`. */
    struct JobSystemConfig {
    public:
        /** @brief The number of worker threads to start. 0 means one less than the number of hardware threads. The main
         * thread also runs jobs, so together they match the hardware. */
        u32 WorkerCount = 0;

        /** @brief Whether to pin worker i to core i, for better cache locality. If that fails, only a warning is
         * logged. */
        bool PinToCores = true;

        /** @brief The size of the job pool, which is rounded up to a power of two. It must be larger than the highest
         * number of unfinished jobs at any time.
         *
         * Jobs that were created but not scheduled keep their slots. Code that creates a whole graph before it
         * schedules any of it therefore needs a pool that fits the whole graph. If the pool is exhausted and no job can
         * run, that is a fatal error. */
        u32 MaxJobs = 8192;

        /** @brief The size of the pool for dependency edges, which limits how many dependencies between unfinished jobs
         * can exist at once. The edges of a job that was never scheduled stay in use until it runs. */
        u32 MaxEdges = 8192;
    };

    /** @brief The engine's lock-free, work-stealing job system, which schedules jobs by their dependencies.
     *
     * All functions are static. Call `Initialize` in `main` right after the memory system starts, and `Shutdown` right
     * before the memory system prints its report.
     *
     * **How it works:** The main thread and each worker own a Chase-Lev deque. A ready job goes into the queue of the
     * thread that scheduled it, and idle workers steal from random queues. A thread that waits for a job runs other
     * jobs in the meantime, so a job may safely create other jobs and wait for them.
     *
     * **Without workers:** If there are no workers, or if `Initialize` wasn't called yet, a job runs inline on the
     * calling thread as soon as its dependencies are finished. The jobs then always run in the same topological order.
     * No thread ever starts without an explicit `Initialize`.
     *
     * **Other threads:** A thread that isn't the main thread or a worker has no queue. Every job that it schedules, and
     * every job that becomes ready through that, runs inline on it before the call returns. A separate thread, such as
     * one for asset streaming, therefore gets no parallelism from submitting jobs. Submit them from the main thread or
     * from inside other jobs instead.
     */
    class JobSystem final {
    public:
        JobSystem() = delete;

        /** @brief Allocates the pools for jobs and edges, and starts the worker threads.
         * @param config The pool sizes, the number of workers, and whether to pin them.
         * @returns `StatusCode::Successful`, or `JobSystemAlreadyInitialized` if `Initialize` was already called. An
         * instance that was only created by using the job system early is replaced.
         */
        static StatusCode Initialize(const JobSystemConfig &config = {});

        /** @brief Stops and joins all workers, asserts that no job is left, and frees the pools. */
        static void Shutdown();

        /** @brief Returns whether the job system exists, either through `Initialize` or because it was used before
         * that. */
        [[nodiscard]] static bool IsInitialized();

        /** @brief Returns the number of threads that run jobs, which is the number of workers plus the main thread. Use
         * it to size scratch memory that each thread needs. */
        [[nodiscard]] static u32 WorkerCount();

        /** @brief Returns the index of the calling thread: 0 for the main thread, 1 to N for workers, and
         * `INVALID_WORKER_INDEX` for any other thread. */
        [[nodiscard]] static u32 CurrentWorkerIndex();

        /** @brief Creates a job from a callable, without scheduling it.
         *
         * The job remembers the memory tag of the calling thread, so that allocations on a worker count for the right
         * subsystem. This never allocates heap memory, and a capture that is too large is a compile error.
         *
         * The callable must not throw. On a worker, an exception ends the process. Inline, it passes through the
         * scheduler and the slot is never freed.
         * @tparam TFunc The callable type, which is called as `fn()`.
         * @param fn The work to run.
         * @returns A handle for `AddDependency`, `Schedule` and `Wait`.
         */
        template <typename TFunc> [[nodiscard]] static JobHandle Create(TFunc &&fn) {
            const JobHandle handle = AcquireSlot();
            ResolveClaimedJob(handle).Emplace(std::forward<TFunc>(fn));
            return handle;
        }

        /** @brief Makes `job` wait for `dependsOn`. Call it after creating `job` and before scheduling it. `dependsOn`
         * may be in any state. If it has already finished, there is nothing to wait for.
         * @param job The job that has to wait. It must be created, but not scheduled yet.
         * @param dependsOn The job that has to finish first.
         */
        static void AddDependency(JobHandle job, JobHandle dependsOn);

        /** @brief Schedules a job that was created earlier. It runs once all of its dependencies have finished.
         * @param job The job to schedule.
         */
        static void Schedule(JobHandle job);

        /** @brief Creates a job without dependencies and schedules it immediately.
         * @tparam TFunc The callable type, which is called as `fn()`.
         * @param fn The work to run.
         * @returns The handle of the scheduled job.
         */
        template <typename TFunc> static JobHandle Run(TFunc &&fn) {
            const JobHandle handle = Create(std::forward<TFunc>(fn));
            Schedule(handle);
            return handle;
        }

        /** @brief Blocks until `job` has finished. The calling thread runs other jobs while it waits, so a job can wait
         * for another job without a deadlock.
         * @param job The job to wait for. An invalid or stale handle returns immediately.
         */
        static void Wait(JobHandle job);

        /** @brief Returns whether `job` has finished. An invalid or stale handle counts as finished.
         * @param job The job to check.
         */
        [[nodiscard]] static bool IsComplete(JobHandle job);

    private:
        /** @brief Claims a free slot and resets it. If `Initialize` wasn't called yet, this creates the instance
         * without workers first. */
        [[nodiscard]] static JobHandle AcquireSlot();

        /** @brief Returns the slot of a handle that was just claimed, so that the callable can be stored in it. */
        [[nodiscard]] static Job &ResolveClaimedJob(JobHandle handle);
    };

} // namespace Vulkyrie
