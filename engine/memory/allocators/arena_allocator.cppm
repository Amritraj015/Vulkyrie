module;

#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>

export module vulkyrie.memory.allocators.arena_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief A bump allocator. An allocation only advances a pointer, and `Reset` frees the whole arena at once.
     * Single allocations can't be freed.
     *
     * The memory is a list of chunks. If the arena runs out of room, it adds a chunk instead of failing. `Reset` keeps
     * all chunks and goes back to the first one, so a caller that repeatedly fills and resets the arena stops
     * allocating once it has reached its high-water mark.
     *
     * Pointers stay valid until `Reset`, because the arena never moves existing allocations when it grows. An arena
     * based on a `std::vector` would move them.
     *
     * The chunks are allocated untracked and reported to `MemoryTracker` as a reserved pool. The report therefore shows
     * them as memory that the subsystem holds, separate from the memory that it uses. As in all allocators of this
     * library, every allocation is also reported as pool usage, so `PoolUsedBytes` is always up to date.
     *
     * That report is the largest part of an allocation's cost, because the allocation itself only advances a pointer.
     * This is a deliberate choice: exact numbers for every allocator matter more than saving one atomic operation.
     *
     * The arena isn't thread-safe. Only one thread may use it, unless the caller synchronizes the access. */
    class ArenaAllocator final {
    public:
        /** @brief Creates an arena with a first chunk of the requested size.
         * @param capacityBytes The size of the first chunk in bytes. It is rounded up to at least `MIN_CHUNK_BYTES`.
         * @param tag The subsystem that the memory counts for. It has no default value, because the memory report can't
         * tell who owns an untagged pool. */
        ArenaAllocator(size_t capacityBytes, MemoryTag tag);

        ~ArenaAllocator();

        VE_DELETE_COPY(ArenaAllocator);

        ArenaAllocator(ArenaAllocator &&other) noexcept;
        ArenaAllocator &operator=(ArenaAllocator &&other) noexcept;

        /** @brief Allocates an aligned block. If the current chunk is full, the arena grows by a new chunk.
         * @param size The size in bytes. For 0, the result isn't null, but must not be dereferenced.
         * @param alignment The alignment in bytes, which must be a power of two.
         * @returns A pointer to uninitialized storage, valid until the next `Reset`. */
        [[nodiscard]] void *Allocate(size_t size, size_t alignment);

        /** @brief Allocates aligned storage for `count` objects of type `T`, without constructing them.
         * @tparam T The object type. Only its size and alignment are used.
         * @param count The number of objects.
         * @returns A pointer to uninitialized storage, valid until the next `Reset`. */
        template <typename T> [[nodiscard]] T *AllocateArray(size_t count = 1) {
            VASSERT(count <= SIZE_MAX / sizeof(T), "Arena allocator array allocation overflows size_t.");

            return static_cast<T *>(Allocate(sizeof(T) * count, alignof(T)));
        }

        /** @brief Allocates storage for one `T` and constructs it there.
         *
         * The arena never calls the destructor, because `Reset` only moves back to the first chunk. If `T` isn't
         * trivially destructible, the caller must destroy the object. The frame graph, for example, destroys the pass
         * payloads in its arena through a stored function pointer.
         * @tparam T The object type.
         * @tparam TArgs The types of the constructor arguments.
         * @param args The arguments for the constructor of `T`.
         * @returns A pointer to the constructed object, valid until the next `Reset`. */
        template <typename T, typename... TArgs> [[nodiscard]] T *Emplace(TArgs &&...args) {
            return std::construct_at(AllocateArray<T>(), std::forward<TArgs>(args)...);
        }

        /** @brief Frees all allocations at once by going back to the first chunk. The chunks are kept, so the next
         * cycle uses the same memory again. Destructors aren't called, so the caller must destroy every non-trivial
         * object in the arena first. */
        void Reset();

        /** @brief Returns the bytes handed out since the last `Reset`. */
        [[nodiscard]] VE_INLINE size_t Used() const {
            return _used;
        }

        /** @brief Returns the total bytes across all retained chunks. */
        [[nodiscard]] VE_INLINE size_t Capacity() const {
            return _capacity;
        }

        /** @brief Returns the highest value that `Used()` has ever reached. A single chunk of this size would have been
         * enough. */
        [[nodiscard]] VE_INLINE size_t HighWaterMark() const {
            return _highWaterMark;
        }

        /** @brief Returns the number of chunks. If there is more than one, some cycle needed more than the initial
         * capacity. Once the arena stops growing, it no longer allocates. */
        [[nodiscard]] VE_INLINE size_t ChunkCount() const {
            return _chunks.size();
        }


    private:
        /** @brief The minimum size of a chunk. Without it, an arena with a tiny capacity would allocate a chunk for
         * almost every allocation. */
        static constexpr size_t MIN_CHUNK_BYTES = 4096;

        /** @brief One contiguous block of arena memory. */
        struct Chunk {
        public:
            std::byte *Memory = nullptr;
            size_t Capacity = 0;
        };

        /** @brief Adds a chunk of at least `minimumBytes`. It is twice as large as the last one, so the arena doesn't
         * have to grow often.
         * @param minimumBytes The size of the allocation that didn't fit. The new chunk must have room for it. */
        void addChunk(size_t minimumBytes);

        /** @brief Frees every chunk. */
        void releaseChunks();

        /** @brief The chunks, in the order in which they were allocated. */
        std::vector<Chunk> _chunks;

        /** @brief The index of the chunk that allocations currently come from. */
        size_t _currentChunk = 0;

        /** @brief Bytes used within the current chunk. */
        size_t _chunkOffset = 0;

        /** @brief Bytes handed out since the last `Reset`, across all chunks. */
        size_t _used = 0;

        /** @brief Total bytes across all retained chunks. */
        size_t _capacity = 0;

        /** @brief The highest value that `_used` has ever reached. */
        size_t _highWaterMark = 0;

        /** @brief The subsystem that the chunks count for. */
        MemoryTag _tag;
    };

} // namespace Vulkyrie
