module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.memory.allocators.pool_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief An allocator whose blocks all have the same size. Allocating and freeing are therefore a single operation
     * on a linked list, without searching, splitting or fragmentation.
     *
     * Use it for many objects of the same size, such as contact manifolds, nodes of the broadphase tree, particles or
     * component records. Use `FreeListAllocator` for different sizes, and `ArenaAllocator` if everything can be freed
     * at once.
     *
     * The links of the free list are stored in the free blocks themselves, so the list needs no extra memory. If no
     * block is free, the pool adds a chunk instead of failing. `Reset` keeps the chunks, so a pool stops allocating
     * once it has reached its final size.
     *
     * The chunks are allocated untracked and reported to `MemoryTracker` as a reserved pool.
     *
     * The pool isn't thread-safe. Only one thread may use it, unless the caller synchronizes the access. */
    class PoolAllocator final {
    public:
        /** @brief Creates a pool of blocks with a fixed size.
         * @param blockSize The size of a block in bytes. It is rounded up so that the block has room for the link of
         * the free list and satisfies `blockAlignment`.
         * @param blockAlignment The alignment of each block, which must be a power of two.
         * @param blocksPerChunk The number of blocks in each chunk. A larger number means fewer but bigger allocations.
         * @param tag The subsystem that the memory counts for. `ArenaAllocator` explains why it has no default value.
         */
        PoolAllocator(size_t blockSize, size_t blockAlignment, size_t blocksPerChunk, MemoryTag tag);

        ~PoolAllocator();

        VE_DELETE_COPY(PoolAllocator);

        PoolAllocator(PoolAllocator &&other) noexcept;
        PoolAllocator &operator=(PoolAllocator &&other) noexcept;

        /** @brief Takes a block from the free list. If none is free, the pool grows by a new chunk.
         * @returns A pointer to the uninitialized block, with the alignment that was passed to the constructor. */
        [[nodiscard]] void *Allocate();

        /** @brief Takes a block as storage for one `T`, without constructing it.
         *
         * There is no `count` parameter, because the blocks have a fixed size. Unlike an arena or a stack, a pool can't
         * return several objects in a row.
         *
         * @tparam T The object type. It must fit the size and the alignment of the blocks.
         * @returns A pointer to uninitialized storage for one object. */
        template <typename T> [[nodiscard]] T *Allocate() {
            VASSERT(sizeof(T) <= _blockSize, "Type is larger than this pool's block size.");
            VASSERT(alignof(T) <= _blockAlignment, "Type is more strictly aligned than this pool's blocks.");

            return static_cast<T *>(Allocate());
        }

        /** @brief Takes a block and constructs a `T` in it.
         *
         * `Free` doesn't call the destructor. If `T` isn't trivially destructible, call `std::destroy_at` before
         * `Free`.
         * @tparam T The object type. It must fit the size and the alignment of the blocks.
         * @tparam TArgs The types of the constructor arguments.
         * @param args The arguments for the constructor of `T`.
         * @returns A pointer to the constructed object. */
        template <typename T, typename... TArgs> [[nodiscard]] T *Emplace(TArgs &&...args) {
            return std::construct_at(Allocate<T>(), std::forward<TArgs>(args)...);
        }

        /** @brief Puts a block back on the free list.
         * @param block A pointer from `Allocate`, or nullptr. */
        void Free(void *block);

        /** @brief Puts all blocks back on the free list and keeps the chunks. Destructors aren't called. */
        void Reset();

        /** @brief Returns the actual size of each block, after rounding. */
        [[nodiscard]] VE_INLINE size_t BlockSize() const {
            return _blockSize;
        }

        /** @brief Returns the number of blocks in all chunks. */
        [[nodiscard]] VE_INLINE size_t Capacity() const {
            return _totalBlocks;
        }

        /** @brief Returns the number of blocks that are currently in use. */
        [[nodiscard]] VE_INLINE size_t UsedBlocks() const {
            return _usedBlocks;
        }

        /** @brief Returns the number of free blocks. */
        [[nodiscard]] VE_INLINE size_t FreeBlocks() const {
            return _totalBlocks - _usedBlocks;
        }

        /** @brief Returns the largest number of blocks that were ever in use at the same time. This is the size that
         * the pool should start with. */
        [[nodiscard]] VE_INLINE size_t PeakUsedBlocks() const {
            return _peakUsedBlocks;
        }

        /** @brief Returns the number of chunks. If there is more than one, the pool has outgrown its initial size. */
        [[nodiscard]] VE_INLINE size_t ChunkCount() const {
            return _chunks.size();
        }

    private:
        /** @brief The link of the free list, which is stored inside a free block. A block must therefore be at least
         * this large. */
        struct FreeBlock {
        public:
            FreeBlock *Next = nullptr;
        };

        /** @brief A contiguous group of blocks. */
        struct Chunk {
        public:
            std::byte *Memory = nullptr;
            size_t Capacity = 0;
            size_t BlockCount = 0;
        };

        /** @brief Returns whether a pointer is the start of a block in one of this pool's chunks.
         * @param block The pointer to check.
         * @returns True if the pointer could have come from this pool. */
        [[nodiscard]] bool ownsBlock(const void *block) const;

        /** @brief Adds a chunk and puts its blocks on the free list. */
        void addChunk();

        /** @brief Puts all blocks of a chunk on the free list, in address order. */
        void threadChunkOntoFreeList(const Chunk &chunk);

        /** @brief Frees every chunk and clears the free list. */
        void releaseChunks();

        /** @brief The chunks, in the order in which they were allocated. */
        std::vector<Chunk> _chunks;

        /** @brief The first block of the free list. It is nullptr if every block is in use. */
        FreeBlock *_freeList = nullptr;

        /** @brief Size of each block after rounding. */
        size_t _blockSize = 0;

        /** @brief Alignment of each block. */
        size_t _blockAlignment = 0;

        /** @brief The number of blocks in each chunk. */
        size_t _blocksPerChunk = 0;

        /** @brief The number of blocks in all chunks. */
        size_t _totalBlocks = 0;

        /** @brief The number of blocks that are currently in use. */
        size_t _usedBlocks = 0;

        /** @brief The highest value that `_usedBlocks` has ever reached. */
        size_t _peakUsedBlocks = 0;

        /** @brief The subsystem that the chunks count for. */
        MemoryTag _tag;
    };

} // namespace Vulkyrie
