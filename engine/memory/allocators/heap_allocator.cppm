module;

#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>

export module vulkyrie.memory.allocators.heap_allocator;

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief A general-purpose allocator without a capacity limit, which several threads may use at the same time.
     *
     * It is slower than the other allocators of this library, but it has none of their restrictions. `ArenaAllocator`
     * can't free single allocations, `PoolAllocator` needs objects of the same size, and `FreeListAllocator` has a
     * fixed budget and only works on one thread. Use one of them if it fits.
     *
     * This one is for memory whose sizes and amount are decided by code outside of the engine, where a fixed budget
     * would only be a guess. It was written for the host allocations of a graphics driver. The memory comes from the
     * process heap. The allocator adds the tag of a subsystem, the size of each allocation, and reallocation.
     *
     * It doesn't reserve any memory in advance. Each allocation is therefore reported to the normal counters of the
     * subsystem in `MemoryTracker`, and not as a reserved pool.
     *
     * Allocating, reallocating and freeing are thread-safe. */
    class HeapAllocator final {
    public:
        /** @brief Creates an allocator whose allocations all count for one subsystem.
         * @param tag The subsystem that the allocations count for. */
        explicit HeapAllocator(MemoryTag tag);

        ~HeapAllocator();

        // This type can't be moved, because its counters describe allocations that other code still holds.
        VE_DELETE_MOVE_AND_COPY(HeapAllocator);

        /** @brief Allocates uninitialized storage.
         * @param size The size in bytes. 0 counts as 1, so that every allocation has its own address.
         * @param alignment The alignment in bytes, which must be a power of two.
         * @returns A pointer to uninitialized storage, or nullptr if the heap has no memory left. */
        [[nodiscard]] void *Allocate(size_t size, size_t alignment = alignof(std::max_align_t));

        /** @brief Resizes an allocation. The contents are kept, up to the smaller of the two sizes.
         * @param pointer A pointer from `Allocate` or `Reallocate`. If it is nullptr, this makes a new allocation.
         * @param size The new size in bytes. 0 frees `pointer` and returns nullptr.
         * @param alignment The alignment of the result, which must be a power of two.
         * @returns A pointer to the resized storage, or nullptr on failure. On failure, `pointer` is still valid and
         * must still be freed. */
        [[nodiscard]] void *Reallocate(void *pointer, size_t size, size_t alignment = alignof(std::max_align_t));

        /** @brief Frees an allocation.
         * @param pointer A pointer from `Allocate` or `Reallocate`, or nullptr. */
        void Free(void *pointer);

        /** @brief Returns the requested size of an allocation.
         * @param pointer A pointer from `Allocate` or `Reallocate`. It must not be nullptr.
         * @returns The size in bytes that the caller asked for, which can be less than what was reserved. */
        [[nodiscard]] static size_t SizeOf(const void *pointer);

        /** @brief Allocates aligned storage for `count` objects of type `T`, without constructing them.
         * @tparam T The object type. Only its size and alignment are used.
         * @param count The number of objects.
         * @returns A pointer to uninitialized storage, or nullptr if the heap has no memory left. */
        template <typename T> [[nodiscard]] T *AllocateArray(size_t count = 1) {
            VASSERT(count <= SIZE_MAX / sizeof(T), "Heap allocator array allocation overflows size_t.");

            return static_cast<T *>(Allocate(sizeof(T) * count, alignof(T)));
        }

        /** @brief Allocates storage for one `T` and constructs it there.
         *
         * `Free` doesn't call the destructor. If `T` isn't trivially destructible, call `std::destroy_at` before
         * `Free`.
         * @tparam T The object type.
         * @tparam TArgs The types of the constructor arguments.
         * @param args The arguments for the constructor of `T`.
         * @returns A pointer to the constructed object, or nullptr if the heap has no memory left. */
        template <typename T, typename... TArgs> [[nodiscard]] T *Emplace(TArgs &&...args) {
            T *storage = AllocateArray<T>();

            return storage == nullptr ? nullptr : std::construct_at(storage, std::forward<TArgs>(args)...);
        }

        /** @brief Returns the payload bytes that are currently in use, without the overhead of the allocations. */
        [[nodiscard]] VE_INLINE size_t Used() const noexcept {
            return mUsed.load(std::memory_order_relaxed);
        }

        /** @brief Returns the number of allocations that haven't been freed yet. */
        [[nodiscard]] VE_INLINE size_t AllocationCount() const noexcept {
            return mAllocationCount.load(std::memory_order_relaxed);
        }

        /** @brief Returns the high-water mark of `Used()`. */
        [[nodiscard]] VE_INLINE size_t HighWaterMark() const noexcept {
            return mHighWaterMark.load(std::memory_order_relaxed);
        }

        /** @brief Returns the subsystem that the allocations count for. */
        [[nodiscard]] VE_INLINE MemoryTag Tag() const noexcept {
            return mTag;
        }

    private:
        /** @brief The payload bytes that are currently in use. */
        std::atomic<size_t> mUsed;

        /** @brief The number of allocations that haven't been freed yet. */
        std::atomic<size_t> mAllocationCount;

        /** @brief The highest value that `_used` has ever reached. */
        std::atomic<size_t> mHighWaterMark;

        /** @brief The subsystem that the allocations count for. */
        MemoryTag mTag;
    };

} // namespace Vulkyrie
