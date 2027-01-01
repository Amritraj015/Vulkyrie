module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.memory.allocators.tracked_std_allocator;

import std;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief An STL-compatible allocator whose memory always counts for a fixed subsystem, no matter which thread or
     * function makes the container grow.
     *
     * `VE_MEMORY_SCOPE` is enough for most allocations. It counts an allocation for the scope that is active at that
     * moment, though. If a container belongs to one subsystem and grows during a call from another one, its memory
     * counts for the wrong one. Here, the tag is part of the container's type, so the memory always counts for `Tag`.
     *
     * The memory still comes from the engine's replaced `operator new`. It therefore appears in the normal counters of
     * the subsystem, and in the table of all allocations if that is turned on. This isn't a separate pool.
     *
     * @tparam T The element type.
     * @tparam Tag The subsystem that the memory counts for. */
    template <typename T, MemoryTag Tag> class TrackedStdAllocator {
    public:
        using value_type = T;

        /** @brief The same allocator for another element type, with the same tag. Node-based containers need it,
         * because they allocate nodes instead of `T`. */
        template <typename TOther> struct rebind {
            using other = TrackedStdAllocator<TOther, Tag>;
        };

        constexpr TrackedStdAllocator() noexcept = default;

        template <typename TOther> constexpr explicit TrackedStdAllocator(const TrackedStdAllocator<TOther, Tag> &) noexcept {
        }

        /** @brief Allocates storage for `count` objects, which counts for `Tag`.
         * @param count The number of objects.
         * @returns A pointer to uninitialized storage.
         * @throws std::bad_alloc on failure. */
        [[nodiscard]] T *allocate(size_t count) {
            // This scope makes the allocation count for the container's tag instead of the caller's. It is the whole
            // purpose of this allocator.
            VE_MEMORY_SCOPE(Tag);

            if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
                return static_cast<T *>(::operator new(count * sizeof(T), std::align_val_t{ alignof(T) }));
            } else {
                return static_cast<T *>(::operator new(count * sizeof(T)));
            }
        }

        /** @brief Frees storage from `allocate`. This needs no scope, because the header of the allocation already
         * stores the subsystem.
         * @param pointer The storage to free.
         * @param count The number of objects that the storage was allocated for. */
        void deallocate(T *pointer, size_t count) noexcept {
            if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
                ::operator delete(pointer, count * sizeof(T), std::align_val_t{ alignof(T) });
            } else {
                ::operator delete(pointer, count * sizeof(T));
            }
        }

        template <typename TOther> bool operator==(const TrackedStdAllocator<TOther, Tag> &) const noexcept {
            return true;
        }
    };

    /** @brief A `std::vector` whose memory counts for a fixed subsystem. */
    template <typename T, MemoryTag Tag> using TrackedVector = std::vector<T, TrackedStdAllocator<T, Tag>>;

    /** @brief A `std::unordered_map` whose memory counts for a fixed subsystem. */
    template <typename TKey, typename TValue, MemoryTag Tag>
    using TrackedUnorderedMap = std::unordered_map<TKey, TValue, std::hash<TKey>, std::equal_to<TKey>, TrackedStdAllocator<std::pair<const TKey, TValue>, Tag>>;

    /** @brief A `std::string` whose memory counts for a fixed subsystem. Short strings are stored inside the object and
     * never use the allocator. */
    template <MemoryTag Tag> using TrackedString = std::basic_string<char, std::char_traits<char>, TrackedStdAllocator<char, Tag>>;

} // namespace Vulkyrie
