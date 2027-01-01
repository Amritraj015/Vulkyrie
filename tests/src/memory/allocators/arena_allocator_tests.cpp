#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>

import std;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;

using namespace Vulkyrie;

namespace {

    constexpr auto TAG = MemoryTag::Core;

} // namespace

TEST_CASE("ArenaAllocator - Allocations are aligned and distinct", "[memory][allocator]") {
    ArenaAllocator arena{ 4096, TAG };

    void *first = arena.Allocate(1, 1);
    void *second = arena.Allocate(8, 8);
    void *third = arena.Allocate(4, 64);

    REQUIRE(first != nullptr);
    REQUIRE(first != second);
    REQUIRE(second != third);

    REQUIRE(reinterpret_cast<uintptr_t>(second) % 8 == 0);
    REQUIRE(reinterpret_cast<uintptr_t>(third) % 64 == 0);

    // The second allocation must start after the first one, even though it must be aligned to 8 bytes.
    REQUIRE(static_cast<std::byte *>(second) >= static_cast<std::byte *>(first) + 1);
}

TEST_CASE("ArenaAllocator - Typed Allocate and Emplace", "[memory][allocator]") {
    ArenaAllocator arena{ 4096, TAG };

    // The count is 1 by default, so the same function allocates a single object and an array.
    u64 *single = arena.AllocateArray<u64>();
    u64 *array = arena.AllocateArray<u64>(16);

    REQUIRE(single != nullptr);
    REQUIRE(reinterpret_cast<uintptr_t>(single) % alignof(u64) == 0);
    REQUIRE(reinterpret_cast<uintptr_t>(array) % alignof(u64) == 0);
    REQUIRE(arena.Used() == sizeof(u64) * 17);

    for (u64 i = 0; i < 16; ++i) {
        array[i] = i;
    }

    REQUIRE(array[15] == 15);

    struct Widget {
        i32 First;
        f32 Second;
    };

    auto *widget = arena.Emplace<Widget>(7, 1.5f);

    REQUIRE(widget->First == 7);
    REQUIRE(widget->Second == 1.5f);
    REQUIRE(reinterpret_cast<uintptr_t>(widget) % alignof(Widget) == 0);
}

TEST_CASE("ArenaAllocator - Reset rewinds without freeing", "[memory][allocator]") {
    ArenaAllocator arena{ 4096, TAG };

    void *first = arena.Allocate(128, 16);
    const size_t capacityBefore = arena.Capacity();

    REQUIRE(arena.Used() == 128);

    arena.Reset();

    REQUIRE(arena.Used() == 0);
    REQUIRE(arena.Capacity() == capacityBefore); // The arena keeps its chunks.

    // The next frame must get the same memory again.
    REQUIRE(arena.Allocate(128, 16) == first);
}

TEST_CASE("ArenaAllocator - Growth keeps earlier pointers valid", "[memory][allocator]") {
    ArenaAllocator arena{ 64, TAG };

    // When the arena grows, it adds another chunk and never moves what it has already returned.
    std::vector<u64 *> pointers;

    // This is much more than MIN_CHUNK_BYTES, so the arena needs several chunks, no matter which capacity was
    // requested.
    for (u64 i = 0; i < 4096; ++i) {
        auto *value = static_cast<u64 *>(arena.Allocate(sizeof(u64), alignof(u64)));
        *value = i;
        pointers.push_back(value);
    }

    REQUIRE(arena.ChunkCount() > 1);

    for (u64 i = 0; i < pointers.size(); ++i) {
        REQUIRE(*pointers[i] == i);
    }
}

TEST_CASE("ArenaAllocator - Steady state stops allocating", "[memory][allocator]") {
    ArenaAllocator arena{ 256, TAG };

    const auto runFrame = [&arena] {
        for (i32 i = 0; i < 200; ++i) {
            (void)arena.Allocate(32, 8);
        }

        arena.Reset();
    };

    runFrame(); // After this, the arena doesn't have to grow anymore.

    const i64 heapBefore = MemoryTracker::TotalAllocated(TAG);
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(TAG);
    const size_t chunksBefore = arena.ChunkCount();

    runFrame();
    runFrame();

    // The arena must not reserve any more chunks, and it must not allocate heap memory to manage them either.
    REQUIRE(MemoryTracker::TotalAllocated(TAG) == heapBefore);
    REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore);
    REQUIRE(arena.ChunkCount() == chunksBefore);
}

TEST_CASE("ArenaAllocator - An allocation larger than a chunk still succeeds", "[memory][allocator]") {
    ArenaAllocator arena{ 128, TAG };

    auto *block = static_cast<std::byte *>(arena.Allocate(64 * 1024, 32));

    REQUIRE(block != nullptr);
    REQUIRE(reinterpret_cast<uintptr_t>(block) % 32 == 0);

    std::memset(block, 0xAB, 64 * 1024);
    REQUIRE(static_cast<u8>(block[64 * 1024 - 1]) == 0xAB);
}

TEST_CASE("ArenaAllocator - Reservation and usage are reported to the tracker", "[memory][allocator]") {
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(TAG);
    const i64 usedBefore = MemoryTracker::PoolUsedBytes(TAG);
    const i64 heapBefore = MemoryTracker::CurrentBytes(TAG);

    {
        ArenaAllocator arena{ 8192, TAG };

        // The chunk counts as reserved and not as used.
        REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore + 8192);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);

        // Every allocation is reported immediately, so the tracker is always exact. The pool, stack and free list
        // allocators do the same.
        (void)arena.Allocate(16, 8);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore + 16);

        (void)arena.Allocate(32, 8);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore + 48);

        arena.Reset();
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
        REQUIRE(MemoryTracker::PoolPeakUsedBytes(TAG) >= usedBefore + 48);

        // The reservation must not count as heap allocations, because the report shows what an arena has reserved
        // separately from the objects that a subsystem has allocated.
        REQUIRE(MemoryTracker::CurrentBytes(TAG) < heapBefore + 8192);
    }

    REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore);
    REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
}
