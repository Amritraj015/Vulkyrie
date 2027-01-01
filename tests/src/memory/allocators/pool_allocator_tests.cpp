#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>

import std;
import vulkyrie.memory.allocators.pool_allocator;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;

using namespace Vulkyrie;

namespace {

    constexpr auto TAG = MemoryTag::GpuVram;

    /** @brief Counts its living instances, so that a test can check whether objects are really constructed and
     * destroyed in the blocks of the pool. */
    struct Tracked {
        static inline i32 LiveCount = 0;

        i32 Value;

        explicit Tracked(i32 value)
            : Value{ value } {
            ++LiveCount;
        }

        ~Tracked() {
            --LiveCount;
        }

        VE_DELETE_MOVE_AND_COPY(Tracked);
    };

} // namespace

TEST_CASE("PoolAllocator - Blocks are distinct, aligned and reusable", "[memory][allocator][pool]") {
    PoolAllocator pool{ 64, 16, 8, TAG };

    REQUIRE(pool.BlockSize() == 64);
    REQUIRE(pool.Capacity() == 8);
    REQUIRE(pool.UsedBlocks() == 0);

    std::set<void *> addresses;

    for (size_t i = 0; i < 8; ++i) {
        void *block = pool.Allocate();

        REQUIRE(block != nullptr);
        REQUIRE(reinterpret_cast<uintptr_t>(block) % 16 == 0);
        REQUIRE(addresses.insert(block).second); // No block may be returned twice.
    }

    REQUIRE(pool.UsedBlocks() == 8);
    REQUIRE(pool.FreeBlocks() == 0);

    // A freed block becomes the first one in the free list, so the next Allocate must return it.
    void *first = *addresses.begin();
    pool.Free(first);

    REQUIRE(pool.UsedBlocks() == 7);
    REQUIRE(pool.Allocate() == first);
}

TEST_CASE("PoolAllocator - Typed Allocate and Emplace", "[memory][allocator][pool]") {
    Tracked::LiveCount = 0;

    PoolAllocator pool{ sizeof(Tracked), alignof(Tracked), 4, TAG };

    // This function deliberately has no parameter for a count, because a pool can't return several blocks that lie next
    // to each other.
    Tracked *raw = pool.Allocate<Tracked>();
    REQUIRE(raw != nullptr);
    REQUIRE(Tracked::LiveCount == 0); // This only returns memory and doesn't construct an object.
    pool.Free(raw);

    Tracked *built = pool.Emplace<Tracked>(5);
    REQUIRE(built->Value == 5);
    REQUIRE(Tracked::LiveCount == 1);

    std::destroy_at(built);
    pool.Free(built);

    REQUIRE(Tracked::LiveCount == 0);
    REQUIRE(pool.UsedBlocks() == 0);
}

TEST_CASE("PoolAllocator - Block size is rounded up to hold the free-list link", "[memory][allocator][pool]") {
    // Each free block stores a pointer to the next one. One byte is too small for that, so the pool must use larger
    // blocks.
    PoolAllocator pool{ 1, 1, 4, TAG };

    REQUIRE(pool.BlockSize() >= sizeof(void *));

    void *a = pool.Allocate();
    void *b = pool.Allocate();

    REQUIRE(a != b);

    pool.Free(a);
    pool.Free(b);

    REQUIRE(pool.UsedBlocks() == 0);
}

TEST_CASE("PoolAllocator - Exhaustion appends a chunk instead of failing", "[memory][allocator][pool]") {
    PoolAllocator pool{ 32, 8, 4, TAG };

    REQUIRE(pool.ChunkCount() == 1);
    REQUIRE(pool.Capacity() == 4);

    std::vector<void *> blocks;

    for (size_t i = 0; i < 10; ++i) {
        void *block = pool.Allocate();
        REQUIRE(block != nullptr);
        blocks.push_back(block);
    }

    REQUIRE(pool.ChunkCount() > 1);
    REQUIRE(pool.Capacity() >= 10);
    REQUIRE(pool.UsedBlocks() == 10);
    REQUIRE(pool.PeakUsedBlocks() == 10);

    // Growing doesn't move any blocks, so the ones from earlier chunks are still valid.
    for (void *block : blocks) {
        pool.Free(block);
    }

    REQUIRE(pool.UsedBlocks() == 0);
}

TEST_CASE("PoolAllocator - Blocks can hold objects with non-trivial lifetimes", "[memory][allocator][pool]") {
    Tracked::LiveCount = 0;

    PoolAllocator pool{ sizeof(Tracked), alignof(Tracked), 4, TAG };

    auto *first = std::construct_at(static_cast<Tracked *>(pool.Allocate()), 11);
    auto *second = std::construct_at(static_cast<Tracked *>(pool.Allocate()), 22);

    REQUIRE(first->Value == 11);
    REQUIRE(second->Value == 22);
    REQUIRE(Tracked::LiveCount == 2);

    std::destroy_at(first);
    pool.Free(first);
    REQUIRE(Tracked::LiveCount == 1);

    std::destroy_at(second);
    pool.Free(second);
    REQUIRE(Tracked::LiveCount == 0);
    REQUIRE(pool.UsedBlocks() == 0);

    // Freeing a null pointer does nothing, as with delete.
    pool.Free(nullptr);
    REQUIRE(pool.UsedBlocks() == 0);
}

TEST_CASE("PoolAllocator - Reset reclaims every block without releasing chunks", "[memory][allocator][pool]") {
    PoolAllocator pool{ 32, 8, 4, TAG };

    for (size_t i = 0; i < 9; ++i) {
        (void)pool.Allocate();
    }

    const size_t chunksBefore = pool.ChunkCount();
    const size_t capacityBefore = pool.Capacity();

    pool.Reset();

    REQUIRE(pool.UsedBlocks() == 0);
    REQUIRE(pool.FreeBlocks() == capacityBefore);
    // The pool keeps its chunks, so that using them again doesn't allocate.
    REQUIRE(pool.ChunkCount() == chunksBefore);

    for (size_t i = 0; i < capacityBefore; ++i) {
        REQUIRE(pool.Allocate() != nullptr);
    }
}

TEST_CASE("PoolAllocator - Reservation and usage are reported to the tracker", "[memory][allocator][pool]") {
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(TAG);
    const i64 usedBefore = MemoryTracker::PoolUsedBytes(TAG);
    const i64 heapBefore = MemoryTracker::CurrentBytes(TAG);

    {
        PoolAllocator pool{ 128, 16, 16, TAG };

        // The whole chunk is reserved immediately, and none of it is in use yet.
        REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore + static_cast<i64>(128 * 16));
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);

        void *first = pool.Allocate();
        void *second = pool.Allocate();

        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore + 256);

        pool.Free(first);
        pool.Free(second);

        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);

        // The reservation must not count as heap allocations. The tracker counts what pools reserve separately.
        REQUIRE(MemoryTracker::CurrentBytes(TAG) < heapBefore + static_cast<i64>(128 * 16));
    }

    // Destroying the pool must also remove its reservation.
    REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore);
    REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
}

TEST_CASE("PoolAllocator - Moving transfers ownership and accounting", "[memory][allocator][pool]") {
    const i64 reservedBefore = MemoryTracker::PoolReservedBytes(TAG);
    const i64 usedBefore = MemoryTracker::PoolUsedBytes(TAG);

    {
        PoolAllocator source{ 64, 8, 8, TAG };
        void *block = source.Allocate();

        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore + 64);

        PoolAllocator moved{ std::move(source) };

        REQUIRE(moved.UsedBlocks() == 1);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore + 64);

        moved.Free(block);
        REQUIRE(MemoryTracker::PoolUsedBytes(TAG) == usedBefore);
    }

    REQUIRE(MemoryTracker::PoolReservedBytes(TAG) == reservedBefore);
}
