#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>

import std;
import vulkyrie.memory.allocators.free_list_allocator;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;

using namespace Vulkyrie;

namespace {

    constexpr auto TAG = MemoryTag::Assets;

} // namespace

TEST_CASE("FreeListAllocator - Allocations are distinct, aligned and non-overlapping", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 64 * 1024, TAG };

    auto *first = static_cast<std::byte *>(allocator.Allocate(100, 8));
    auto *second = static_cast<std::byte *>(allocator.Allocate(200, 32));
    auto *third = static_cast<std::byte *>(allocator.Allocate(50, 64));

    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    REQUIRE(third != nullptr);

    REQUIRE(reinterpret_cast<uintptr_t>(second) % 32 == 0);
    REQUIRE(reinterpret_cast<uintptr_t>(third) % 64 == 0);

    // Fill each block completely. If two blocks overlapped, this would change the contents of the other one.
    std::memset(first, 0xAA, 100);
    std::memset(second, 0xBB, 200);
    std::memset(third, 0xCC, 50);

    REQUIRE(static_cast<u8>(first[99]) == 0xAA);
    REQUIRE(static_cast<u8>(second[199]) == 0xBB);
    REQUIRE(static_cast<u8>(third[49]) == 0xCC);

    REQUIRE(allocator.AllocationCount() == 3);
}

TEST_CASE("FreeListAllocator - Typed Allocate and Emplace propagate exhaustion", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 4096, TAG };

    u64 *array = allocator.AllocateArray<u64>(8);
    REQUIRE(array != nullptr);
    REQUIRE(reinterpret_cast<uintptr_t>(array) % alignof(u64) == 0);

    i32 *value = allocator.Emplace<i32>(99);
    REQUIRE(value != nullptr);
    REQUIRE(*value == 99);

    allocator.Free(array);
    allocator.Free(value);

    // This allocator can run out of memory. The typed functions must then return nullptr, and must not construct an
    // object there.
    FreeListAllocator tiny{ 64, TAG };

    REQUIRE(tiny.AllocateArray<u64>(4096) == nullptr);
    REQUIRE(tiny.Emplace<std::array<u64, 512>>() == nullptr);
}

TEST_CASE("FreeListAllocator - Freed space is reused", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 8192, TAG };

    void *block = allocator.Allocate(256, 16);
    REQUIRE(block != nullptr);

    allocator.Free(block);
    REQUIRE(allocator.AllocationCount() == 0);

    // The size and the alignment are the same, so the block that was just freed must be used again.
    REQUIRE(allocator.Allocate(256, 16) == block);
}

TEST_CASE("FreeListAllocator - Adjacent free blocks coalesce", "[memory][allocator][freelist]") {
    constexpr size_t CAPACITY = 4096;
    FreeListAllocator allocator{ CAPACITY, TAG };

    const size_t wholeRegion = allocator.LargestFreeBlock();

    void *a = allocator.Allocate(512, 16);
    void *b = allocator.Allocate(512, 16);
    void *c = allocator.Allocate(512, 16);

    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    REQUIRE(c != nullptr);

    // Free the middle block first. Both of its neighbors are still in use, so it can't be merged with anything yet.
    allocator.Free(b);
    const size_t afterMiddle = allocator.LargestFreeBlock();

    // Now free both neighbors. All three blocks must be merged with the free memory behind them, in both directions.
    allocator.Free(a);
    allocator.Free(c);

    REQUIRE(allocator.AllocationCount() == 0);
    REQUIRE(allocator.Used() == 0);
    REQUIRE(allocator.LargestFreeBlock() > afterMiddle);

    // Without merging, the memory would still be split into three parts, and this allocation couldn't succeed.
    REQUIRE(allocator.LargestFreeBlock() == wholeRegion);
    REQUIRE(allocator.Allocate(wholeRegion, 1) != nullptr);
}

TEST_CASE("FreeListAllocator - Fragmentation is visible without coalescing opportunities", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 8192, TAG };

    std::vector<void *> blocks;

    for (i32 i = 0; i < 8; ++i) {
        void *block = allocator.Allocate(256, 16);
        REQUIRE(block != nullptr);
        blocks.push_back(block);
    }

    // Free every second block, so that the free parts are separated by blocks that are still in use.
    for (size_t i = 0; i < blocks.size(); i += 2) {
        allocator.Free(blocks[i]);
    }

    // There is enough free memory in total, but each of the free parts is small. LargestFreeBlock exists to show
    // exactly this.
    REQUIRE(allocator.LargestFreeBlock() < allocator.Capacity() - allocator.Used());
    // The unused memory at the end is still large enough for this.
    REQUIRE(allocator.Allocate(2048, 16) != nullptr);

    for (size_t i = 1; i < blocks.size(); i += 2) {
        allocator.Free(blocks[i]);
    }
}

TEST_CASE("FreeListAllocator - A request that cannot fit returns nullptr", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 1024, TAG };

    // This allocator deliberately never grows, so that it can't use more memory than it was given.
    REQUIRE(allocator.Allocate(4096, 8) == nullptr);
    REQUIRE(allocator.AllocationCount() == 0);

    void *block = allocator.Allocate(256, 8);
    REQUIRE(block != nullptr);
    REQUIRE(allocator.Allocate(1024, 8) == nullptr);

    allocator.Free(block);
}

TEST_CASE("FreeListAllocator - Reset returns the region to one free block", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 4096, TAG };

    const size_t wholeRegion = allocator.LargestFreeBlock();

    for (i32 i = 0; i < 4; ++i) {
        REQUIRE(allocator.Allocate(256, 16) != nullptr);
    }

    REQUIRE(allocator.AllocationCount() == 4);

    allocator.Reset();

    REQUIRE(allocator.AllocationCount() == 0);
    REQUIRE(allocator.Used() == 0);
    REQUIRE(allocator.LargestFreeBlock() == wholeRegion);
}

TEST_CASE("FreeListAllocator - Zero-sized requests get distinct addresses", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 4096, TAG };

    // As with operator new, an allocation of 0 bytes gets its own address.
    void *first = allocator.Allocate(0, 8);
    void *second = allocator.Allocate(0, 8);

    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    REQUIRE(first != second);
}

TEST_CASE("FreeListAllocator - Churn keeps the region consistent", "[memory][allocator][freelist]") {
    FreeListAllocator allocator{ 32 * 1024, TAG };

    std::vector<void *> live;
    std::set<void *> seen;

    // Allocate and free blocks of different sizes in turn, so that blocks are split, merged and used again many times.
    for (i32 round = 0; round < 200; ++round) {
        const size_t size = 16 + static_cast<size_t>((round * 37) % 400);

        if (void *block = allocator.Allocate(size, 16); block != nullptr) {
            std::memset(block, round & 0xFF, size);
            live.push_back(block);
            seen.insert(block);
        }

        if (live.size() > 12) {
            allocator.Free(live.front());
            live.erase(live.begin());
        }
    }

    for (void *block : live) {
        allocator.Free(block);
    }

    REQUIRE(allocator.AllocationCount() == 0);
    REQUIRE(allocator.Used() == 0);
    // The allocator must have used some addresses again, and not only moved forward through its memory.
    REQUIRE(seen.size() > 1);

    // After all of that, the free memory must be a single block again.
    REQUIRE(allocator.Allocate(allocator.LargestFreeBlock(), 1) != nullptr);
}

TEST_CASE("FreeListAllocator - Reservation and usage are reported to the tracker", "[memory][allocator][freelist]") {
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(TAG);
    const i64 usedBefore = MemoryTracker::PoolUsedBytes(TAG);

    {
        FreeListAllocator allocator{ 16384, TAG };

        REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore + 16384);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);

        void *block = allocator.Allocate(1000, 16);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) >= usedBefore + 1000);

        allocator.Free(block);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
    }

    REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore);
    REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
}
