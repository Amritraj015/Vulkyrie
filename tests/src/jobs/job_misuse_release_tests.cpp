// Tests for wrong use of the job system in Release builds. A Debug build asserts in these cases, so the tests only
// exist in Release. There, a mistake may have a wrong result, but its effect must be limited: it must never access
// memory outside of the pools, and it must never wait forever.
#if !defined(VE_DEBUG)

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.jobs.job_system;
import tests.jobs.jobs_test_support;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.jobs.job;

using namespace Vulkyrie;

TEST_CASE("Release: AddDependency after the successor already ran is contained", "[jobs]") {
    std::atomic<u32> runs{ 0 };

    const JobHandle late = JobSystem::Run([&runs] { runs.fetch_add(1, std::memory_order_relaxed); });
    JobSystem::Wait(late);
    REQUIRE(runs.load(std::memory_order_relaxed) == 1);

    const JobHandle slow = JobSystem::Create([] {});
    // This is wrong on purpose, because `late` has already run.
    JobSystem::AddDependency(late, slow);
    JobSystem::Schedule(slow);
    JobSystem::Wait(slow);

    // Wait(slow) returns as soon as slow is marked as finished. Its successors are only released after that, so give
    // `late` some time to run again.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (runs.load(std::memory_order_relaxed) < 2 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }

    // `late` may run a second time or not at all. Both are acceptable. What must never happen is that FinishJob uses
    // JOB_EDGE_LIST_CLOSED as an index into the edge pool, which would crash.
    const u32 total = runs.load(std::memory_order_relaxed);
    REQUIRE(total >= 1);
    REQUIRE(total <= 2);
}

TEST_CASE("Release: a full pool of scheduled jobs drains via assist instead of livelocking", "[jobs]") {
    // Restart the job system with a very small pool.
    JobSystem::Shutdown();
    {
        JobSystemConfig config{};
        config.WorkerCount = 2;
        config.PinToCores = false;
        config.MaxJobs = 64;
        config.MaxEdges = 64;
        JobSystem::Initialize(config);
    }

    // There are many more jobs than slots. When AcquireSlot finds no free slot, it must run some of the waiting jobs
    // itself, which frees their slots.
    constexpr u32 kJobs = 2000;
    std::atomic<u32> executed{ 0 };

    std::vector<JobHandle> handles;
    handles.reserve(kJobs);
    for (u32 i = 0; i < kJobs; ++i) {
        handles.push_back(JobSystem::Run([&executed] { executed.fetch_add(1, std::memory_order_relaxed); }));
    }
    for (const JobHandle &handle : handles) {
        JobSystem::Wait(handle);
    }

    REQUIRE(executed.load(std::memory_order_relaxed) == kJobs);

    // Restore the configuration of the listener for the next tests.
    JobSystem::Shutdown();
    JobSystemConfig config{};
    config.PinToCores = false;
    JobSystem::Initialize(config);
}

TEST_CASE("Release: a pool fully in flight on workers is not misdiagnosed as a permanent stall", "[jobs]") {
    // If AssistOne fails, that only shows that this thread found no work. Here, all slots belong to jobs that are
    // running on the workers, so there is nothing to steal and nothing left to schedule. Create must then wait until a
    // slot is free, and must not mistake this for a permanent stall. The stall check aborts after 5 seconds, so the
    // jobs take longer than that. This is why the test takes about 6.5 seconds.
    JobSystem::Shutdown();
    {
        JobSystemConfig config{};
        config.WorkerCount = 4;
        config.PinToCores = false;
        config.MaxJobs = 4;
        config.MaxEdges = 64;
        JobSystem::Initialize(config);
    }

    static constexpr auto kJobDuration = std::chrono::milliseconds(6500);

    std::atomic<u32> started{ 0 };
    std::atomic<u32> done{ 0 };
    std::vector<JobHandle> longJobs;
    longJobs.reserve(4);
    for (u32 i = 0; i < 4; ++i) {
        longJobs.push_back(JobSystem::Run([&started, &done] {
            started.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::sleep_for(kJobDuration);
            done.fetch_add(1, std::memory_order_relaxed);
        }));
    }

    // Wait until every job is running on a worker. The pool is then full, and all queues are empty.
    while (started.load(std::memory_order_relaxed) < 4) {
        std::this_thread::yield();
    }

    const auto submitStart = std::chrono::steady_clock::now();
    const JobHandle extra = JobSystem::Run([&done] { done.fetch_add(1, std::memory_order_relaxed); });
    const auto blocked = std::chrono::steady_clock::now() - submitStart;

    // If the stall check were wrong, the process would have aborted after about 5 seconds. Checking the time proves
    // that AcquireSlot really waited for longer than that.
    REQUIRE(blocked >= std::chrono::seconds(5));

    JobSystem::Wait(extra);
    for (const JobHandle &handle : longJobs) {
        JobSystem::Wait(handle);
    }
    REQUIRE(done.load(std::memory_order_relaxed) == 5);

    // Restore the configuration of the listener for the next tests.
    JobSystem::Shutdown();
    JobSystemConfig config{};
    config.PinToCores = false;
    JobSystem::Initialize(config);
}

TEST_CASE("Release: an exhausted edge pool drains via assist instead of livelocking", "[jobs]") {
    // The same as the test above for the edge pool. AllocateEdge has its own loop for a pool that is used up. Edges
    // also become free at another time than slots, because that only happens when a finished job goes through its list
    // of successors. This test has enough slots, so only the edges run out.
    const Tests::JobSystemConfigRestorer restorer{};

    JobSystem::Shutdown();
    {
        JobSystemConfig config{};
        config.WorkerCount = 2;
        config.PinToCores = false;
        config.MaxJobs = 512; // This is more than the 200 slots that the test needs at once.
        config.MaxEdges = 8;  // This is far fewer than the 100 dependencies of the test.
        JobSystem::Initialize(config);
    }

    constexpr u32 kPairs = 100;
    static constexpr auto kHeadDuration = std::chrono::milliseconds(1);

    std::atomic<u32> executed{ 0 };
    std::vector<JobHandle> tails;
    tails.reserve(kPairs);

    for (u32 i = 0; i < kPairs; ++i) {
        // The first job of each pair is slow on purpose. Its edge only becomes free when it finishes. If it were fast,
        // the two workers would free the eight edges faster than this loop uses them, and the code under test would
        // never run.
        const JobHandle head = JobSystem::Create([&executed] {
            std::this_thread::sleep_for(kHeadDuration);
            executed.fetch_add(1, std::memory_order_relaxed);
        });
        const JobHandle tail = JobSystem::Create([&executed] { executed.fetch_add(1, std::memory_order_relaxed); });

        // Each pair uses an edge until its first job has run. From the ninth pair on, the pool is empty, and
        // AddDependency must run some of the waiting jobs to get an edge.
        JobSystem::AddDependency(tail, head);
        JobSystem::Schedule(head);
        JobSystem::Schedule(tail);

        tails.push_back(tail);
    }

    for (const JobHandle &handle : tails) {
        JobSystem::Wait(handle);
    }

    REQUIRE(executed.load(std::memory_order_relaxed) == 2U * kPairs);
}

// This test only runs manually, because it must end with an abort of the process. Its tag hides it from normal runs and
// from "[jobs]". Run it with:
//     build/clang-all-release/tests/tests "[jobs-stall-abort]"
//
// Expected result: after about 5 seconds, a fatal error in the log says that the pool is exhausted and that no job is
// running. The process then aborts with exit code 134.
TEST_CASE("Manual: a pool held entirely by created-but-unscheduled jobs aborts loudly", "[.][jobs-stall-abort]") {
    // A run with only this test doesn't start the logger, so start it here. Otherwise, the fatal error wouldn't be
    // visible.
    (void)Logger::InitializeLogger(LoggerType::Console);

    JobSystem::Shutdown();
    JobSystemConfig config{};
    config.WorkerCount = 2;
    config.PinToCores = false;
    config.MaxJobs = 4;
    config.MaxEdges = 64;
    JobSystem::Initialize(config);

    std::vector<JobHandle> held;
    held.reserve(4);
    for (u32 i = 0; i < 4; ++i) {
        held.push_back(JobSystem::Create([] {}));
    }

    // This can never succeed, so it must log a fatal error and abort. It must not wait forever.
    (void)JobSystem::Create([] {});
    FAIL("unreachable - the Create above must abort the process");
}

// This test also only runs manually. It creates the same permanent stall from inside a job, which is where the
// documentation recommends creating jobs. The job that waits here counts as running itself. If the stall check only
// asked whether any job is running, it would wait forever. It must therefore leave out the jobs that are waiting on
// this thread, and must still abort. Run it with:
//     build/clang-all-release/tests/tests "[jobs-stall-abort-in-job]"
//
// Expected result: after about 5 seconds, a fatal error in the log, and then an abort with exit code 134.
TEST_CASE("Manual: a builder job that exhausts the pool from inside its own body aborts loudly", "[.][jobs-stall-abort-in-job]") {
    (void)Logger::InitializeLogger(LoggerType::Console);

    JobSystem::Shutdown();
    JobSystemConfig config{};
    config.WorkerCount = 2;
    config.PinToCores = false;
    config.MaxJobs = 4;
    config.MaxEdges = 64;
    JobSystem::Initialize(config);

    const JobHandle builder = JobSystem::Run([] {
        std::vector<JobHandle> held;
        held.reserve(3);
        for (u32 i = 0; i < 3; ++i) {
            // These 3 jobs and the slot of this job fill the pool.
            held.push_back(JobSystem::Create([] {}));
        }
        // This must log a fatal error and abort after about 5 seconds.
        (void)JobSystem::Create([] {});
    });
    JobSystem::Wait(builder);
    FAIL("unreachable - the builder job must abort the process");
}

#endif // !defined(VE_DEBUG)
