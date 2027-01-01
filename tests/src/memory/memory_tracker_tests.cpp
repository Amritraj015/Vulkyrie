// Importing `memory_scope` also links `global_new_delete.o` into the tests, through the anchor in that module. The
// tests have their own `main`, so nothing else would do that. If the anchor didn't work, the allocations below wouldn't
// change the counters, and these tests would fail.

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;

using namespace Vulkyrie;

namespace {

    // Storing a pointer here makes it visible outside of the function. Otherwise, the compiler may remove the pair of
    // new and delete (C++ N3664). It is atomic, because several threads of a test write to it.
    std::atomic<void *> gMemorySink{ nullptr };

    // Reading the size from a volatile variable hides its value from the compiler, which could otherwise remove the
    // allocation.
    [[nodiscard]] std::size_t RuntimeSize(std::size_t value) {
        volatile std::size_t v = value;
        return v;
    }

    constexpr MemoryTag kThreadTag = MemoryTag::Networking;
    constexpr std::size_t kThreadCount = 8;
    constexpr std::size_t kIterations = 1000;

} // namespace

TEST_CASE("MemoryTracker attributes a scoped allocation to the correct subsystem", "[memory]") {
    const i64 currentBefore = MemoryTracker::CurrentBytes(MemoryTag::Physics);
    const i64 liveBefore = MemoryTracker::LiveAllocations(MemoryTag::Physics);
    const i64 totalBefore = MemoryTracker::TotalAllocated(MemoryTag::Physics);

    const std::size_t size = RuntimeSize(4096);

    char *buffer = nullptr;
    {
        VE_MEMORY_SCOPE(MemoryTag::Physics);
        buffer = new char[size];
    }
    // Otherwise, the compiler may remove the allocation.
    gMemorySink.store(buffer, std::memory_order_relaxed);
    buffer[0] = char{ 1 };
    buffer[size - 1] = char{ 2 };

    // While the memory is allocated, the counter for Physics must contain it. This proves that the operator new of the
    // engine is used.
    REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::Physics) - currentBefore >= static_cast<i64>(size));
    REQUIRE(MemoryTracker::LiveAllocations(MemoryTag::Physics) == liveBefore + 1);
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Physics) - totalBefore >= static_cast<i64>(size));

    // The bytes that were allocated minus the bytes that were freed must always be the current bytes.
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Physics) - MemoryTracker::TotalFreed(MemoryTag::Physics) ==
            MemoryTracker::CurrentBytes(MemoryTag::Physics));

    delete[] buffer;

    // After the memory was freed, both counters must have their old values again.
    REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::Physics) == currentBefore);
    REQUIRE(MemoryTracker::LiveAllocations(MemoryTag::Physics) == liveBefore);
}

TEST_CASE("MemoryScope pushes and pops the current tag; nested scopes attribute to the innermost", "[memory]") {
    REQUIRE(CurrentMemoryTag() == MemoryTag::Untagged);

    {
        VE_MEMORY_SCOPE(MemoryTag::Physics);
        REQUIRE(CurrentMemoryTag() == MemoryTag::Physics);

        {
            VE_MEMORY_SCOPE(MemoryTag::Rendering);
            REQUIRE(CurrentMemoryTag() == MemoryTag::Rendering);

            const i64 physicsBefore = MemoryTracker::CurrentBytes(MemoryTag::Physics);
            const i64 renderingBefore = MemoryTracker::CurrentBytes(MemoryTag::Rendering);

            const std::size_t size = RuntimeSize(2048);
            char *pointer = new char[size];
            gMemorySink.store(pointer, std::memory_order_relaxed);
            pointer[0] = char{ 7 };

            // The allocation must count for the inner scope (Rendering) and not for the outer one (Physics).
            REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::Rendering) - renderingBefore >= static_cast<i64>(size));
            REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::Physics) == physicsBefore);

            delete[] pointer;
        }

        // After the inner scope has ended, the tag of the outer one must be active again.
        REQUIRE(CurrentMemoryTag() == MemoryTag::Physics);
    }

    REQUIRE(CurrentMemoryTag() == MemoryTag::Untagged);
}

TEST_CASE("MemoryTracker peak bytes is a monotonic high-water mark", "[memory]") {
    VE_MEMORY_SCOPE(MemoryTag::Materials);

    const i64 peakBefore = MemoryTracker::PeakBytes(MemoryTag::Materials);

    const std::size_t big = RuntimeSize(64 * 1024);
    char *large = new char[big];
    gMemorySink.store(large, std::memory_order_relaxed);
    large[0] = char{ 1 };

    const i64 peakAfterBig = MemoryTracker::PeakBytes(MemoryTag::Materials);
    REQUIRE(peakAfterBig >= peakBefore + static_cast<i64>(big));

    delete[] large;

    // Freeing memory must not lower the peak.
    REQUIRE(MemoryTracker::PeakBytes(MemoryTag::Materials) == peakAfterBig);

    // A smaller allocation must not lower it either.
    const std::size_t small = RuntimeSize(1024);
    char *tiny = new char[small];
    gMemorySink.store(tiny, std::memory_order_relaxed);
    tiny[0] = char{ 1 };
    REQUIRE(MemoryTracker::PeakBytes(MemoryTag::Materials) == peakAfterBig);
    delete[] tiny;
}

TEST_CASE("MemoryTracker reconciles under concurrent allocation with no negative counters", "[memory]") {
    const i64 currentBefore = MemoryTracker::CurrentBytes(kThreadTag);
    const i64 liveBefore = MemoryTracker::LiveAllocations(kThreadTag);

    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);

    for (std::size_t t = 0; t < kThreadCount; ++t) {
        threads.emplace_back([]() {
            for (std::size_t i = 0; i < kIterations; ++i) {
                VE_MEMORY_SCOPE(kThreadTag);
                const std::size_t size = RuntimeSize(128);
                char *pointer = new char[size];
                gMemorySink.store(pointer, std::memory_order_relaxed);
                pointer[0] = char{ 1 };
                delete[] pointer;
            }
        });
    }

    for (std::thread &thread : threads) {
        thread.join();
    }

    // Everything was freed, so the counters must have their old values again and must not be negative.
    REQUIRE(MemoryTracker::CurrentBytes(kThreadTag) == currentBefore);
    REQUIRE(MemoryTracker::LiveAllocations(kThreadTag) == liveBefore);
    REQUIRE(MemoryTracker::CurrentBytes(kThreadTag) >= 0);
    REQUIRE(MemoryTracker::LiveAllocations(kThreadTag) >= 0);
    REQUIRE(MemoryTracker::TotalAllocated(kThreadTag) - MemoryTracker::TotalFreed(kThreadTag) == MemoryTracker::CurrentBytes(kThreadTag));
}
