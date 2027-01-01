// Tests for handles that don't refer to a current job. A JobHandle can outlive its job, so every function must accept a
// handle that is empty, that points outside of the pool, or whose slot now belongs to a newer job. The generation in
// the handle exists to detect that last case. The other tests of the job system only use handles of current jobs.

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.jobs.job_system;
import tests.jobs.jobs_test_support;
import vulkyrie.core.types;
import vulkyrie.jobs.job;

using namespace Vulkyrie;

// These functions don't depend on any state, so the compiler can check them.
static_assert(!JobHandle{}.IsValid(), "A default-constructed handle names no job.");
static_assert(JobHandle{ 0, 0 }.IsValid(), "Slot 0 is a real slot; only the sentinel index is invalid.");
static_assert(JobHandle{ 4, 1 } == JobHandle{ 4, 1 });
static_assert(!(JobHandle{ 4, 1 } == JobHandle{ 4, 2 }), "The generation is part of a handle's identity, not decoration.");
static_assert(PackEdgeHead(u32{ 3 }, u32{ 9 }) == ((u64{ 3 } << 32U) | u64{ 9 }));
static_assert(PackEdgeHead(u32{ 0 }, JOB_EDGE_LIST_CLOSED) != PackEdgeHead(u32{ 1 }, JOB_EDGE_LIST_CLOSED),
              "The packed head tags the generation so an edge push cannot link into the wrong incarnation.");

TEST_CASE("Handles that name no job are inert on every entry point", "[jobs]") {
    constexpr JobHandle kInvalid{};
    REQUIRE_FALSE(kInvalid.IsValid());

    REQUIRE(JobSystem::IsComplete(kInvalid)); // An empty handle counts as finished.
    JobSystem::Wait(kInvalid);                // This must return immediately and must not wait forever.
    JobSystem::Schedule(kInvalid);            // This must be ignored before any slot is accessed.

    // This index looks valid but is outside of the pool. The functions must detect that and not access the pool with
    // it. Only the two functions that read are tested, because Schedule and AddDependency deliberately assert in Debug
    // builds if a handle is this wrong.
    constexpr JobHandle kOutOfRange{ std::numeric_limits<std::size_t>::max() - 1U, 1 };
    REQUIRE(kOutOfRange.IsValid());
    REQUIRE(JobSystem::IsComplete(kOutOfRange));
    JobSystem::Wait(kOutOfRange);

    // An empty handle as a prerequisite counts as already finished. The successor must run, and not wait forever for a
    // job that doesn't exist.
    std::atomic<bool> ran{ false };
    const JobHandle successor = JobSystem::Create([&ran] { ran.store(true, std::memory_order_relaxed); });
    JobSystem::AddDependency(successor, kInvalid);
    JobSystem::Schedule(successor);
    JobSystem::Wait(successor);

    REQUIRE(ran.load(std::memory_order_relaxed));
}

TEST_CASE("A handle whose slot was recycled is stale, never an alias for the new incarnation", "[jobs]") {
    const Tests::JobSystemConfigRestorer restorer{};

    // With only two slots, each slot is used again after two jobs at the latest. With the default of 8,192 slots, the
    // test would need thousands of jobs for that.
    JobSystem::Shutdown();
    {
        JobSystemConfig config{};
        config.WorkerCount = 1;
        config.PinToCores = false;
        config.MaxJobs = 2;
        config.MaxEdges = 8;
        JobSystem::Initialize(config);
    }

    const JobHandle recycled = JobSystem::Run([] {});
    JobSystem::Wait(recycled);

    // Use both slots several times, so that the slot of the first handle belongs to a much later generation. Each job
    // finishes before the next one is created, so both slots are always free and are taken in turn.
    constexpr u32 kCycles = 8;

    std::atomic<u32> executed{ 0 };
    for (u32 i = 0; i < kCycles; ++i) {
        const JobHandle handle = JobSystem::Run([&executed] { executed.fetch_add(1, std::memory_order_relaxed); });
        JobSystem::Wait(handle);
    }
    REQUIRE(executed.load(std::memory_order_relaxed) == kCycles);

    // The job of the old handle has finished, so the handle must count as finished. Waiting for it must return, and
    // must not wait for the newer job in that slot.
    REQUIRE(JobSystem::IsComplete(recycled));
    JobSystem::Wait(recycled);

    // The same applies to an old handle as a prerequisite. It counts as finished, and the newer job in its slot must
    // not get an edge.
    std::atomic<bool> ran{ false };
    const JobHandle successor = JobSystem::Create([&ran] { ran.store(true, std::memory_order_relaxed); });
    JobSystem::AddDependency(successor, recycled);
    JobSystem::Schedule(successor);
    JobSystem::Wait(successor);

    REQUIRE(ran.load(std::memory_order_relaxed));
}
