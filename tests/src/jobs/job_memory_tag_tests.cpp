// The stack of `MemoryScope` is thread-local. Without further work, the allocations of a job would count as
// MemoryTag::Untagged as soon as a worker thread runs it. `JobSystem::Create` therefore stores the tag of the calling
// thread, and the job runs inside a scope with that tag. This test checks that a VE_MEMORY_SCOPE on the main thread
// also applies to the jobs that were created in it.

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.jobs.job_system;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.jobs.job;

using namespace Vulkyrie;

namespace {

    // Storing the pointer here makes it visible outside of the function. Otherwise, the compiler may remove the pair of
    // new and delete (C++ N3664). The size is hidden from the compiler for the same reason. memory_tracker_tests.cpp
    // does both in the same way.
    std::atomic<void *> gMemorySink{ nullptr };

    [[nodiscard]] std::size_t RuntimeSize(std::size_t value) {
        volatile std::size_t v = value;
        return v;
    }

} // namespace

TEST_CASE("Jobs inherit the submitting thread's memory tag across threads", "[jobs][memory]") {
    const i64 physicsBefore = MemoryTracker::CurrentBytes(MemoryTag::Physics);

    std::atomic<MemoryTag> observedTag{ MemoryTag::Untagged };
    std::atomic<i64> observedPhysicsDelta{ 0 };

    JobHandle handle{};
    {
        VE_MEMORY_SCOPE(MemoryTag::Physics);
        handle = JobSystem::Run([&observedTag, &observedPhysicsDelta, physicsBefore] {
            // Any thread may run this job. It must see the tag of the thread that created it.
            observedTag.store(CurrentMemoryTag(), std::memory_order_relaxed);

            const std::size_t size = RuntimeSize(1U << 20U);
            char *buffer = new char[size];
            // Otherwise, the compiler may remove the allocation.
            gMemorySink.store(buffer, std::memory_order_relaxed);
            buffer[0] = char{ 1 };
            buffer[size - 1] = char{ 2 };

            observedPhysicsDelta.store(MemoryTracker::CurrentBytes(MemoryTag::Physics) - physicsBefore, std::memory_order_relaxed);
            delete[] buffer;
        });
    }

    JobSystem::Wait(handle);

    REQUIRE(observedTag.load(std::memory_order_relaxed) == MemoryTag::Physics);
#if !defined(VE_MEMORY_DISABLE_GLOBAL_NEW)
    // The counters only change if the operator new of the engine is installed. Builds with sanitizers leave it out
    // (VE_MEMORY_DISABLE_GLOBAL_NEW). The check of the tag above also works without it.
    REQUIRE(observedPhysicsDelta.load(std::memory_order_relaxed) >= static_cast<i64>(1U << 20U));
#endif
}

TEST_CASE("A job created outside any memory scope attributes to Untagged, not a stale tag", "[jobs][memory]") {
    std::atomic<MemoryTag> observedTag{ MemoryTag::Physics };

    const JobHandle handle = JobSystem::Run([&observedTag] { observedTag.store(CurrentMemoryTag(), std::memory_order_relaxed); });
    JobSystem::Wait(handle);

    REQUIRE(observedTag.load(std::memory_order_relaxed) == MemoryTag::Untagged);
}
