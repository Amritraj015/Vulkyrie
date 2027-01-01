module;

#include <cstddef>

export module vulkyrie.memory.allocators.untracked_allocator;

import std;

// NOTE: This module deliberately imports no engine module. The memory tracker uses this allocator for its own data, so
// the lowest layers of the memory library must be able to use it without loading other modules, which may allocate
// memory themselves.
export namespace Vulkyrie {

    /** @brief An STL-compatible allocator that calls `std::malloc` and `std::free` directly, and bypasses the engine's
     * replaced `operator new`.
     *
     * Only the memory tracker needs it, because the tracker can't allocate its own memory through the path that it
     * tracks. With the default allocator, its table of live allocations would call `operator new` on every insert. That
     * would call the tracker, which would insert again, and so on. This allocator breaks that loop, and keeps the
     * tracker's own memory out of its report.
     *
     * Don't use it for ordinary engine data, because its memory doesn't appear in the counters of any subsystem. Use
     * `TrackedStdAllocator` instead.
     *
     * @tparam T The element type. */
    template <typename T> class UntrackedAllocator {
    public:
        using value_type = T;

        constexpr UntrackedAllocator() noexcept = default;

        template <typename TOther> constexpr explicit UntrackedAllocator(const UntrackedAllocator<TOther> &) noexcept {
        }

        /** @brief Allocates storage for `count` objects.
         * @param count Number of objects.
         * @returns Pointer to uninitialized storage.
         * @throws std::bad_alloc if the request overflows or `malloc` fails. */
        [[nodiscard]] T *allocate(size_t count) {
            if (count > (static_cast<size_t>(-1) / sizeof(T))) {
                throw std::bad_alloc{};
            }

            const size_t bytes = count * sizeof(T);
            void *memory = nullptr;

            if constexpr (alignof(T) > alignof(std::max_align_t)) {
                // aligned_alloc requires a size that is a multiple of the alignment.
                const size_t alignedBytes = (bytes + alignof(T) - 1) & ~(alignof(T) - 1);
                memory = std::aligned_alloc(alignof(T), alignedBytes);
            } else {
                memory = std::malloc(bytes);
            }

            if (nullptr == memory) {
                throw std::bad_alloc{};
            }

            return static_cast<T *>(memory);
        }

        /** @brief Frees storage from `allocate`.
         * @param pointer The storage to free.
         * @param count Unused. The interface of an allocator requires it. */
        void deallocate(T *pointer, size_t count) noexcept {
            (void)count;
            std::free(pointer);
        }

        template <typename TOther> bool operator==(const UntrackedAllocator<TOther> &) const noexcept {
            return true;
        }
    };

} // namespace Vulkyrie
