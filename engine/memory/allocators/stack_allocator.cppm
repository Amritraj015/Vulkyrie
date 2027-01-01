module;

#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>

export module vulkyrie.memory.allocators.stack_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief A position in a `StackAllocator`. Take one before a group of allocations, and use it to free all of them
     * at once. It only has a meaning for the allocator that created it. */
    struct StackMarker {
    public:
        /** @brief @brief The index of the chunk that was in use. */
        size_t Chunk = 0;
        /** @brief @brief The offset in that chunk. */
        size_t Offset = 0;
        /** @brief @brief The number of bytes in use when the marker was taken. */
        size_t Used = 0;
    };

    /** @brief A bump allocator that can also free allocations in reverse order.
     *
     * An arena can only free everything, and a general-purpose allocator can free anything. A stack can free everything
     * that was allocated since a marker. This suits temporary memory: a function takes a marker, allocates whatever it
     * needs, and frees all of it at the end, without tracking single allocations.
     *
     * If the stack runs out of room, it adds a chunk instead of failing. The chunks are kept when allocations are
     * freed, so the stack stops allocating once it has reached its high-water mark. Markers stay valid when the stack
     * grows, because they store a chunk and an offset instead of a pointer.
     *
     * The chunks are allocated untracked and reported to `MemoryTracker` as a reserved pool.
     *
     * The stack isn't thread-safe. Only one thread may use it, unless the caller synchronizes the access. */
    class StackAllocator final {
    public:
        /** @brief Creates a stack with a first chunk.
         * @param capacityBytes The size of the first chunk in bytes. It is rounded up to at least `MIN_CHUNK_BYTES`.
         * @param tag The subsystem that the memory counts for. `ArenaAllocator` explains why it has no default value.
         */
        StackAllocator(size_t capacityBytes, MemoryTag tag);

        ~StackAllocator();

        VE_DELETE_COPY(StackAllocator);

        StackAllocator(StackAllocator &&other) noexcept;
        StackAllocator &operator=(StackAllocator &&other) noexcept;

        /** @brief Allocates an aligned block at the top of the stack.
         * @param size The size in bytes.
         * @param alignment The alignment in bytes, which must be a power of two.
         * @returns A pointer to uninitialized storage. It is valid until an earlier marker is freed or the stack is
         * reset. */
        [[nodiscard]] void *Allocate(size_t size, size_t alignment);

        /** @brief Allocates aligned storage for `count` objects of type `T`, without constructing them.
         * @tparam T The object type. Only its size and alignment are used.
         * @param count The number of objects.
         * @returns A pointer to uninitialized storage. It is valid until an earlier marker is freed or the stack is
         * reset. */
        template <typename T> [[nodiscard]] T *AllocateArray(size_t count = 1) {
            VASSERT(count <= SIZE_MAX / sizeof(T), "Stack allocator array allocation overflows size_t.");

            return static_cast<T *>(Allocate(sizeof(T) * count, alignof(T)));
        }

        /** @brief Allocates storage for one `T` and constructs it there.
         *
         * The stack never calls the destructor, because `FreeToMarker` and `Reset` only move the top of the stack. If
         * `T` isn't trivially destructible, the caller must destroy the object.
         * @tparam T The object type.
         * @tparam TArgs The types of the constructor arguments.
         * @param args The arguments for the constructor of `T`.
         * @returns A pointer to the constructed object. It is valid until an earlier marker is freed or the stack is
         * reset. */
        template <typename T, typename... TArgs> [[nodiscard]] T *Emplace(TArgs &&...args) {
            return std::construct_at(AllocateArray<T>(), std::forward<TArgs>(args)...);
        }

        /** @brief Returns the current top of the stack, for a later `FreeToMarker`. */
        [[nodiscard]] StackMarker GetMarker() const;

        /** @brief Frees everything that was allocated since a marker was taken. Destructors aren't called, so the
         * caller must destroy every non-trivial object in that memory first.
         * @param marker A marker from `GetMarker` of this allocator. */
        void FreeToMarker(const StackMarker &marker);

        /** @brief Frees everything and keeps the chunks. */
        void Reset();

        /** @brief Returns the number of bytes that are currently in use. */
        [[nodiscard]] VE_INLINE size_t Used() const {
            return _used;
        }

        /** @brief Returns the total bytes across all retained chunks. */
        [[nodiscard]] VE_INLINE size_t Capacity() const {
            return _capacity;
        }

        /** @brief Returns the highest value that `Used()` has ever reached. */
        [[nodiscard]] VE_INLINE size_t HighWaterMark() const {
            return _highWaterMark;
        }

        /** @brief Returns the number of backing chunks. */
        [[nodiscard]] VE_INLINE size_t ChunkCount() const {
            return _chunks.size();
        }


    private:
        /** @brief The minimum size of a chunk. */
        static constexpr size_t MIN_CHUNK_BYTES = 4096;

        /** @brief One contiguous block of stack memory. */
        struct Chunk {
        public:
            std::byte *Memory = nullptr;
            size_t Capacity = 0;
        };

        /** @brief Adds a chunk with room for at least `minimumBytes`. */
        void addChunk(size_t minimumBytes);

        /** @brief Frees every chunk. */
        void releaseChunks();

        /** @brief The chunks, in the order in which they were allocated. */
        std::vector<Chunk> _chunks;

        /** @brief The index of the chunk that allocations currently come from. */
        size_t _currentChunk = 0;

        /** @brief Bytes used within the current chunk. */
        size_t _chunkOffset = 0;

        /** @brief The number of bytes in use in all chunks. */
        size_t _used = 0;

        /** @brief Total bytes across all retained chunks. */
        size_t _capacity = 0;

        /** @brief The highest value that `_used` has ever reached. */
        size_t _highWaterMark = 0;

        /** @brief The subsystem that the chunks count for. */
        MemoryTag _tag;
    };

    /** @brief An RAII guard that takes a marker when it is constructed, and frees everything up to that marker when it
     * is destroyed. This also works for an early return or an exception, where a `FreeToMarker` call at the end of a
     * function would be skipped. */
    class StackAllocatorScope final {
    public:
        /** @brief Takes a marker on `allocator`.
         * @param allocator The stack whose allocations are freed by the destructor. */
        explicit StackAllocatorScope(StackAllocator &allocator)
            : _allocator{ allocator }
            , _marker{ allocator.GetMarker() } {
        }

        ~StackAllocatorScope() {
            _allocator.FreeToMarker(_marker);
        }

        VE_DELETE_MOVE_AND_COPY(StackAllocatorScope);

    private:
        StackAllocator &_allocator;
        StackMarker _marker;
    };

} // namespace Vulkyrie
