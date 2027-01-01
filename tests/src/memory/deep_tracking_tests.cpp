#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import tests.memory.memory_test_support;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_record;

using namespace Vulkyrie;
using namespace Vulkyrie::MemoryTests;

namespace {

    constexpr bool kCallstacksEnabled = VE_MEMORY_CALLSTACKS != 0;

    /** @brief Returns the record for an address, or nothing if the table doesn't contain it. */
    [[nodiscard]] std::optional<AllocationRecord> FindRecord(const void *address) {
        const UntrackedVector<AllocationRecord> records = MemoryTracker::LiveAllocationRecords();
        const auto it = std::ranges::find(records, address, &AllocationRecord::Address);

        if (it == records.end()) {
            return std::nullopt;
        }

        return *it;
    }

} // namespace

TEST_CASE("MemoryTracker - Deep tracking is on in debug builds", "[memory][deep]") {
    // The following tests need deep tracking, which can be compiled out. This test shows whether the current build has
    // it.
    INFO("deep tracking: " << MemoryTracker::DeepTrackingEnabled() << ", callstacks: " << kCallstacksEnabled);

#if defined(VE_DEBUG)
    REQUIRE(MemoryTracker::DeepTrackingEnabled());
#endif

    SUCCEED();
}

TEST_CASE("MemoryTracker - An allocation enters and leaves the deep table", "[memory][deep]") {
    if (!MemoryTracker::DeepTrackingEnabled() || !GlobalNewOverrideActive()) {
        SUCCEED("Deep tracking or the global new override is disabled in this build.");
        return;
    }

    // No other allocation in the tests is likely to have this size, so the record can be identified by it.
    constexpr std::size_t DISTINCTIVE_SIZE = 4099;

    std::byte *block = nullptr;

    {
        VE_MEMORY_SCOPE(MemoryTag::Platform);
        block = new std::byte[DISTINCTIVE_SIZE];
    }

    const std::optional<AllocationRecord> record = FindRecord(block);

    REQUIRE(record.has_value());
    REQUIRE(record->Size >= DISTINCTIVE_SIZE);
    // The record contains the tag that was active when the memory was allocated.
    REQUIRE(record->Tag == MemoryTag::Platform);
    REQUIRE(record->ThreadId != 0);

    delete[] block;

    REQUIRE_FALSE(FindRecord(block).has_value());
}

TEST_CASE("MemoryTracker - Outstanding allocations are detectable as a leak", "[memory][deep]") {
    if (!MemoryTracker::DeepTrackingEnabled() || !GlobalNewOverrideActive()) {
        SUCCEED("Deep tracking or the global new override is disabled in this build.");
        return;
    }

    constexpr std::size_t LEAK_SIZE = 8192;
    constexpr auto TAG = MemoryTag::ThirdParty;
    constexpr std::size_t TAG_INDEX = static_cast<std::size_t>(TAG);

    const LeakSummary before = MemoryTracker::CollectLeakSummary();

    std::byte *leaked = nullptr;

    {
        VE_MEMORY_SCOPE(TAG);
        leaked = new std::byte[LEAK_SIZE];
    }

    const LeakSummary during = MemoryTracker::CollectLeakSummary();

    REQUIRE(during.Count == before.Count + 1);
    REQUIRE(during.Bytes >= before.Bytes + static_cast<i64>(LEAK_SIZE));
    REQUIRE(during.BytesByTag[TAG_INDEX] >= before.BytesByTag[TAG_INDEX] + static_cast<i64>(LEAK_SIZE));

    // After the memory was freed, the table must contain exactly as much as at the start. A check for leaks relies on
    // this.
    delete[] leaked;

    const LeakSummary after = MemoryTracker::CollectLeakSummary();

    REQUIRE(after.Count == before.Count);
    REQUIRE(after.BytesByTag[TAG_INDEX] == before.BytesByTag[TAG_INDEX]);
}

TEST_CASE("MemoryTracker - Deep records agree with the cheap counters", "[memory][deep]") {
    if (!MemoryTracker::DeepTrackingEnabled() || !GlobalNewOverrideActive()) {
        SUCCEED("Deep tracking or the global new override is disabled in this build.");
        return;
    }

    constexpr auto TAG = MemoryTag::Editor;
    constexpr std::size_t ALLOCATION_COUNT = 64;
    constexpr std::size_t BLOCK_SIZE = 512;

    // Reserve this before measuring, because the buffer of the vector is an allocation too.
    std::vector<std::byte *> blocks;
    blocks.reserve(ALLOCATION_COUNT);

    const i64 liveBefore = MemoryTracker::LiveAllocations(TAG);
    const i64 bytesBefore = MemoryTracker::CurrentBytes(TAG);
    const LeakSummary deepBefore = MemoryTracker::CollectLeakSummary();

    {
        VE_MEMORY_SCOPE(TAG);

        for (std::size_t i = 0; i < ALLOCATION_COUNT; ++i) {
            blocks.push_back(new std::byte[BLOCK_SIZE]);
        }
    }

    // The counters and the table are updated by different code, but they must contain the same numbers.
    REQUIRE(MemoryTracker::LiveAllocations(TAG) == liveBefore + static_cast<i64>(ALLOCATION_COUNT));
    REQUIRE(MemoryTracker::CurrentBytes(TAG) >= bytesBefore + static_cast<i64>(ALLOCATION_COUNT * BLOCK_SIZE));
    REQUIRE(MemoryTracker::CollectLeakSummary().Count == deepBefore.Count + static_cast<i64>(ALLOCATION_COUNT));

    for (std::byte *block : blocks) {
        delete[] block;
    }

    REQUIRE(MemoryTracker::LiveAllocations(TAG) == liveBefore);
    REQUIRE(MemoryTracker::CurrentBytes(TAG) == bytesBefore);
    REQUIRE(MemoryTracker::CollectLeakSummary().Count == deepBefore.Count);
}

TEST_CASE("MemoryTracker - Deep table reconciles under concurrent allocation", "[memory][deep]") {
    if (!MemoryTracker::DeepTrackingEnabled() || !GlobalNewOverrideActive()) {
        SUCCEED("Deep tracking or the global new override is disabled in this build.");
        return;
    }

    constexpr auto TAG = MemoryTag::Input;
    constexpr std::size_t THREAD_COUNT = 8;
    constexpr std::size_t PER_THREAD = 256;

    const LeakSummary before = MemoryTracker::CollectLeakSummary();
    const i64 liveBefore = MemoryTracker::LiveAllocations(TAG);

    std::atomic<i64> observedRecords{ 0 };

    // The block destroys the vector and everything that belongs to the threads before the table is checked again.
    // Otherwise, their own allocations would be counted too.
    {
        std::vector<std::thread> threads;
        threads.reserve(THREAD_COUNT);

        for (std::size_t t = 0; t < THREAD_COUNT; ++t) {
            threads.emplace_back([&observedRecords, t] {
                VE_MEMORY_SCOPE(TAG);

                std::vector<std::byte *> local;
                local.reserve(PER_THREAD);

                for (std::size_t i = 0; i < PER_THREAD; ++i) {
                    // Use different sizes, so that the addresses are spread over the shards of the table.
                    local.push_back(new std::byte[64 + ((i + t) % 97)]);
                }

                observedRecords.fetch_add(static_cast<i64>(local.size()), std::memory_order_relaxed);

                for (std::byte *block : local) {
                    delete[] block;
                }
            });
        }

        for (std::thread &thread : threads) {
            thread.join();
        }
    }

    REQUIRE(observedRecords.load() == static_cast<i64>(THREAD_COUNT * PER_THREAD));

    const LeakSummary after = MemoryTracker::CollectLeakSummary();

    // Each entry must have been removed again. Many of them were added by another thread.
    REQUIRE(after.Count == before.Count);
    REQUIRE(after.Bytes == before.Bytes);
    REQUIRE(MemoryTracker::LiveAllocations(TAG) == liveBefore);
    REQUIRE(MemoryTracker::CurrentBytes(TAG) >= 0);
}

TEST_CASE("MemoryTracker - Top allocation sites reflect the callstack build flag", "[memory][deep]") {
    if (!MemoryTracker::DeepTrackingEnabled() || !GlobalNewOverrideActive()) {
        SUCCEED("Deep tracking or the global new override is disabled in this build.");
        return;
    }

    std::byte *block = nullptr;

    {
        VE_MEMORY_SCOPE(MemoryTag::Audio);
        block = new std::byte[16384];
    }

    const UntrackedVector<AllocationSite> sites = MemoryTracker::TopAllocationSites(8);

    if (kCallstacksEnabled) {
        // With call stacks, the allocation above must belong to a place in the code.
        REQUIRE_FALSE(sites.empty());
        REQUIRE(sites.front().LiveBytes > 0);

        // The places are sorted by size, with the largest one first, because that is what somebody who looks for leaks
        // needs.
        for (std::size_t i = 1; i < sites.size(); ++i) {
            REQUIRE(sites[i - 1].LiveBytes >= sites[i].LiveBytes);
        }
    } else {
        // Without call stacks, allocations can't be grouped. The function must then return nothing, and not a single
        // "unknown" group, which would only repeat the counters.
        REQUIRE(sites.empty());
    }

    delete[] block;
}
