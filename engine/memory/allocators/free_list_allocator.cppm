module;

#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>

export module vulkyrie.memory.allocators.free_list_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief A general-purpose allocator inside one reserved region. Allocations can have any size and can be freed in
     * any order, and neighboring free blocks are merged.
     *
     * It can do more than the other allocators, but it is slower, because an allocation has to search a free list and a
     * free has to look at the neighboring blocks. Use `ArenaAllocator` if everything can be freed at once, and
     * `PoolAllocator` if all objects have the same size. Use this one to give a subsystem a fixed budget that it can't
     * exceed, with all of its memory in one contiguous region.
     *
     * Each block stores its own size and the size of the physically previous block (boundary tags). A free can
     * therefore find both neighbors in constant time and merge with them. The free blocks form a doubly linked list
     * whose links are stored in the blocks themselves, so the list needs no extra memory.
     *
     * This allocator never grows, because that would need a second region and would break the fixed budget. `Allocate`
     * returns nullptr if there is no suitable block.
     *
     * The region is allocated untracked and reported to `MemoryTracker` as a reserved pool.
     *
     * The allocator isn't thread-safe. Only one thread may use it, unless the caller synchronizes the access. */
    class FreeListAllocator final {
    public:
        /** @brief Reserves a fixed region for all allocations.
         * @param capacityBytes The size of the region in bytes.
         * @param tag The subsystem that the region counts for. `ArenaAllocator` explains why it has no default value.
         */
        FreeListAllocator(size_t capacityBytes, MemoryTag tag);

        ~FreeListAllocator();

        VE_DELETE_COPY(FreeListAllocator);

        FreeListAllocator(FreeListAllocator &&other) noexcept;
        FreeListAllocator &operator=(FreeListAllocator &&other) noexcept;

        /** @brief Finds a free block that is large enough. If the rest of the block can be used for another allocation,
         * it is split off.
         * @param size The size in bytes. 0 counts as 1, so that every allocation has its own address.
         * @param alignment The alignment in bytes, which must be a power of two.
         * @returns A pointer to uninitialized storage, or nullptr if no free block is large enough. */
        [[nodiscard]] void *Allocate(size_t size, size_t alignment = alignof(std::max_align_t));

        /** @brief Allocates aligned storage for `count` objects of type `T`, without constructing them.
         * @tparam T The object type. Only its size and alignment are used.
         * @param count The number of objects.
         * @returns A pointer to uninitialized storage, or nullptr if no free block is large enough. */
        template <typename T> [[nodiscard]] T *AllocateArray(size_t count = 1) {
            VASSERT(count <= SIZE_MAX / sizeof(T), "Free list allocator array allocation overflows size_t.");

            return static_cast<T *>(Allocate(sizeof(T) * count, alignof(T)));
        }

        /** @brief Allocates storage for one `T` and constructs it there.
         *
         * `Free` doesn't call the destructor. If `T` isn't trivially destructible, call `std::destroy_at` before
         * `Free`.
         * @tparam T The object type.
         * @tparam TArgs The types of the constructor arguments.
         * @param args The arguments for the constructor of `T`.
         * @returns A pointer to the constructed object, or nullptr if no free block is large enough. In that case,
         * nothing is constructed. */
        template <typename T, typename... TArgs> [[nodiscard]] T *Emplace(TArgs &&...args) {
            T *storage = AllocateArray<T>();

            return storage == nullptr ? nullptr : std::construct_at(storage, std::forward<TArgs>(args)...);
        }

        /** @brief Frees a block and merges it with its free neighbors.
         * @param pointer A pointer from `Allocate`, or nullptr. */
        void Free(void *pointer);

        /** @brief Frees all allocations at once, so that the whole region is one free block again. Destructors aren't
         * called. */
        void Reset();

        /** @brief Returns the size of the reserved region. */
        [[nodiscard]] VE_INLINE size_t Capacity() const {
            return _capacity;
        }

        /** @brief Returns the payload bytes that are currently in use, without the overhead of the blocks. */
        [[nodiscard]] VE_INLINE size_t Used() const {
            return _used;
        }

        /** @brief Returns the number of allocations that haven't been freed yet. */
        [[nodiscard]] VE_INLINE size_t AllocationCount() const {
            return _allocationCount;
        }

        /** @brief Returns the high-water mark of `Used()`. */
        [[nodiscard]] VE_INLINE size_t HighWaterMark() const {
            return _highWaterMark;
        }

        /** @brief Returns the size of the largest single allocation that would currently fit, without alignment
         * padding. Compare it with `Capacity() - Used()` to detect fragmentation. If it is much smaller, there is
         * enough free memory, but it is split into small pieces. */
        [[nodiscard]] size_t LargestFreeBlock() const;


    private:
        /** @brief The header in front of every block, free or not. `PrevSize` makes it possible to merge with the
         * previous block without searching for it. */
        struct BlockHeader {
        public:
            /** @brief @brief The size of the whole block in bytes, including the header. */
            size_t Size = 0;
            /** @brief @brief The size of the whole physically previous block. It is 0 for the first block. */
            size_t PrevSize = 0;
            /** @brief @brief Whether this block is in the free list. */
            bool Free = true;
        };

        /** @brief The links of the free list, which are stored in the payload of a free block. A payload therefore
         * always has room for at least two pointers. */
        struct FreeNode {
        public:
            FreeNode *Next = nullptr;
            FreeNode *Prev = nullptr;
        };

        /** @brief The distance back to the block header, stored directly in front of every returned pointer. Alignment
         * padding makes this distance vary, so `Free` needs it to find the header. */
        using PayloadOffset = u32;

        /** @brief The minimum payload size, so that every block has room for the links of the free list. */
        static constexpr size_t MIN_PAYLOAD = sizeof(FreeNode);

        /** @brief The number of bytes between the start of a block and its first possible payload address. */
        static constexpr size_t BLOCK_OVERHEAD = sizeof(BlockHeader) + sizeof(PayloadOffset);

        /** @brief Returns the header of the block that a returned pointer belongs to. */
        [[nodiscard]] static BlockHeader *headerFromPayload(void *pointer);

        /** @brief Returns the block physically after `block`, or nullptr if it is the last. */
        [[nodiscard]] BlockHeader *nextBlock(BlockHeader *block) const;

        /** @brief Returns the block physically before `block`, or nullptr if it is the first. */
        [[nodiscard]] BlockHeader *previousBlock(BlockHeader *block) const;

        /** @brief Adds a block to the free list. */
        void pushFree(BlockHeader *block);

        /** @brief Removes a block from the free list. */
        void popFree(BlockHeader *block);

        /** @brief Merges a free block with its free neighbors and returns the resulting block. */
        [[nodiscard]] BlockHeader *coalesce(BlockHeader *block);

        /** @brief Releases the reserved region. */
        void releaseRegion();

        /** @brief The reserved region. */
        std::byte *_memory = nullptr;

        /** @brief Size of the reserved region. */
        size_t _capacity = 0;

        /** @brief The first block of the doubly linked free list. */
        FreeNode *_freeList = nullptr;

        /** @brief The payload bytes that are currently in use. */
        size_t _used = 0;

        /** @brief The number of allocations that haven't been freed yet. */
        size_t _allocationCount = 0;

        /** @brief The highest value that `_used` has ever reached. */
        size_t _highWaterMark = 0;

        /** @brief The subsystem that the region counts for. */
        MemoryTag _tag;
    };

} // namespace Vulkyrie
