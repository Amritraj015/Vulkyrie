// The other job tests get a running job system with several workers from the run listener. These tests check what is
// different without that:
// - what Initialize and Shutdown do in each state,
// - the job system without workers, which starts if it is used before Initialize,
// - jobs from threads that don't belong to the job system.
//
// All of this is public behavior. The case without workers matters most, because every tool and test program that never
// calls Initialize uses it.

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.jobs.job_system;
import vulkyrie.core.status_codes;
import tests.jobs.jobs_test_support;
import vulkyrie.core.types;
import vulkyrie.jobs.job;

using namespace Vulkyrie;

TEST_CASE("Initialize on an already-initialized system is refused and leaves it running", "[jobs]") {
    REQUIRE(JobSystem::IsInitialized());
    const u32 workersBefore = JobSystem::WorkerCount();

    JobSystemConfig config{};
    config.WorkerCount = 2;
    config.PinToCores = false;
    REQUIRE(JobSystem::Initialize(config) == StatusCode::JobSystemAlreadyInitialized);

    // The running job system must not have changed. It must keep its workers and still run jobs.
    REQUIRE(JobSystem::WorkerCount() == workersBefore);

    std::atomic<bool> ran{ false };
    const JobHandle handle = JobSystem::Run([&ran] { ran.store(true, std::memory_order_relaxed); });
    JobSystem::Wait(handle);
    REQUIRE(ran.load(std::memory_order_relaxed));
}

TEST_CASE("Shutdown returns the job system to the uninitialized state", "[jobs]") {
    const Tests::JobSystemConfigRestorer restorer{};

    JobSystem::Shutdown();

    REQUIRE_FALSE(JobSystem::IsInitialized());
    REQUIRE(JobSystem::WorkerCount() == 1);                           // Only the calling thread is left.
    REQUIRE(JobSystem::CurrentWorkerIndex() == INVALID_WORKER_INDEX); // Shutdown has released the queue of this thread.

    // These functions must still work after the shutdown, and must not access a null pointer.
    REQUIRE(JobSystem::IsComplete(JobHandle{}));
    JobSystem::Wait(JobHandle{});

    JobSystem::Shutdown(); // A second call does nothing.
    REQUIRE_FALSE(JobSystem::IsInitialized());
}

TEST_CASE("A first use before Initialize bootstraps a synchronous zero-worker instance", "[jobs]") {
    const Tests::JobSystemConfigRestorer restorer{};

    JobSystem::Shutdown();
    REQUIRE_FALSE(JobSystem::IsInitialized());

    // These are deliberately plain flags and not atomics. Without workers, every job runs on this thread. If that ever
    // changes, this code is a data race.
    bool ran = false;
    const JobHandle handle = JobSystem::Create([&ran] { ran = true; });

    REQUIRE(JobSystem::IsInitialized()); // Create has started the job system.
    REQUIRE(JobSystem::WorkerCount() == 1);
    REQUIRE(JobSystem::CurrentWorkerIndex() == 0); // This thread started it, so it owns queue 0.
    REQUIRE_FALSE(ran);                            // The job isn't scheduled yet.
    REQUIRE_FALSE(JobSystem::IsComplete(handle));

    JobSystem::Schedule(handle);

    REQUIRE(ran); // The job ran before Schedule returned.
    REQUIRE(JobSystem::IsComplete(handle));
}

TEST_CASE("Initialize transparently replaces a lazily bootstrapped instance", "[jobs]") {
    const Tests::JobSystemConfigRestorer restorer{};

    JobSystem::Shutdown();
    JobSystem::Wait(JobSystem::Run([] {})); // This starts the job system without workers.
    REQUIRE(JobSystem::IsInitialized());
    REQUIRE(JobSystem::WorkerCount() == 1);

    JobSystemConfig config{};
    config.WorkerCount = 3;
    config.PinToCores = false;

    // The job system that started on its own may be replaced, so this succeeds. If Initialize had been called before,
    // this would return JobSystemAlreadyInitialized.
    REQUIRE(JobSystem::Initialize(config) == StatusCode::Successful);
    REQUIRE(JobSystem::WorkerCount() == 4); // 3 workers and the main thread.
    REQUIRE(JobSystem::CurrentWorkerIndex() == 0);

    // The new workers must run the jobs, so each job must see an index that belongs to them.
    constexpr u32 kJobs = 256;

    std::atomic<u32> outOfRange{ 0 };
    std::vector<JobHandle> handles;
    handles.reserve(kJobs);

    for (u32 i = 0; i < kJobs; ++i) {
        handles.push_back(JobSystem::Run([&outOfRange] {
            if (JobSystem::CurrentWorkerIndex() >= JobSystem::WorkerCount()) {
                outOfRange.fetch_add(1, std::memory_order_relaxed);
            }
        }));
    }

    for (const JobHandle &handle : handles) {
        JobSystem::Wait(handle);
    }

    REQUIRE(outOfRange.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("A foreign thread has no worker index and runs the work it schedules inline", "[jobs]") {
    REQUIRE(JobSystem::IsInitialized());

    std::atomic<u32> foreignIndex{ 0 };
    std::atomic<u32> indexInsideJob{ 0 };
    std::atomic<bool> ranBeforeScheduleReturned{ false };
    std::atomic<std::thread::id> executingThread{};

    std::thread foreign([&foreignIndex, &indexInsideJob, &ranBeforeScheduleReturned, &executingThread] {
        foreignIndex.store(JobSystem::CurrentWorkerIndex(), std::memory_order_relaxed);

        bool ran = false;
        const JobHandle handle = JobSystem::Create([&ran, &indexInsideJob, &executingThread] {
            ran = true;
            indexInsideJob.store(JobSystem::CurrentWorkerIndex(), std::memory_order_relaxed);
            executingThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
        });

        JobSystem::Schedule(handle);

        // A thread that doesn't belong to the job system has no queue, so its jobs run on that thread before Schedule
        // returns. `ran` can be a plain bool because of that.
        ranBeforeScheduleReturned.store(ran, std::memory_order_relaxed);

        JobSystem::Wait(handle);
    });

    const std::thread::id foreignId = foreign.get_id();
    foreign.join();

    REQUIRE(foreignIndex.load(std::memory_order_relaxed) == INVALID_WORKER_INDEX);
    REQUIRE(ranBeforeScheduleReturned.load(std::memory_order_relaxed));
    REQUIRE(executingThread.load(std::memory_order_relaxed) == foreignId);
    REQUIRE(indexInsideJob.load(std::memory_order_relaxed) == INVALID_WORKER_INDEX);
}

TEST_CASE("A long dependency chain unwinds in order on the synchronous inline path", "[jobs]") {
    const Tests::JobSystemConfigRestorer restorer{};

    // Without workers, a finished job runs the next one directly and doesn't queue it (FinishJob -> OnJobReady ->
    // ExecutePackedJob). The whole chain therefore uses a single call stack. The chain is short on purpose: this test
    // should fail if a call needs much more stack, but it doesn't look for the limit of about 10^5 that the header
    // documents.
    constexpr u32 kDepth = 1000;

    // The Create below then starts the job system without workers.
    JobSystem::Shutdown();

    std::vector<u32> executionOrder;
    executionOrder.reserve(kDepth);

    std::vector<JobHandle> chain;
    chain.reserve(kDepth);

    for (u32 i = 0; i < kDepth; ++i) {
        chain.push_back(JobSystem::Create([&executionOrder, i] { executionOrder.push_back(i); }));

        if (i > 0) {
            JobSystem::AddDependency(chain[i], chain[i - 1]);
        }
    }

    // Schedule the last job first. Nothing can run until the first job is scheduled, and that call then runs the whole
    // chain.
    for (u32 i = kDepth; i-- > 1;) {
        JobSystem::Schedule(chain[i]);
    }

    REQUIRE(executionOrder.empty());

    JobSystem::Schedule(chain[0]);
    JobSystem::Wait(chain[kDepth - 1]);

    REQUIRE(executionOrder.size() == kDepth);

    u32 outOfOrder = 0;
    for (u32 i = 0; i < kDepth; ++i) {
        if (executionOrder[i] != i) {
            ++outOfOrder;
        }
    }
    REQUIRE(outOfOrder == 0);
}
