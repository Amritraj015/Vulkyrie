#include "vulkyrie_macros.hpp"

#include <cstddef>
#include <cstdint>
#include <new>

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;

#include "allocators/allocation_block.hpp"

// ----------------------------------------------------------------------------------------------
// The linker anchor.
//
// The linker leaves out a file of a static library if nothing refers to it, and the operators below would then never
// replace the standard ones. `memory_scope.cppm` contains a reference to this function, so the linker keeps this file
// in every executable that links `vulkyrie_memory`.
//
// This function must exist even if the operators below are compiled out, because that reference always exists.
// ----------------------------------------------------------------------------------------------
namespace Vulkyrie::detail {
    int ForceLinkGlobalNewDelete() {
        return 0;
    }
} // namespace Vulkyrie::detail

#if !defined(VE_MEMORY_DISABLE_GLOBAL_NEW)

// This makes CurrentMemoryTag and the block helpers in `detail::` visible, because the code in this file is at global
// scope and not in namespace Vulkyrie.
using namespace Vulkyrie;

namespace {

    /** @brief Allocates `size` payload bytes with the given `alignment`. They count for the innermost memory scope of
     * the calling thread.
     * @returns The payload pointer, or nullptr on failure, which includes a size that overflows. */
    [[nodiscard]] void *TrackedAlloc(std::size_t size, std::size_t alignment) {
        return detail::AllocateBlock(size, alignment, CurrentMemoryTag(), detail::BlockOwner::GlobalNew);
    }

    /** @brief Frees a pointer from TrackedAlloc and updates the tracker. */
    void TrackedFree(void *pointer) noexcept {
        if (nullptr == pointer) {
            return;
        }

        detail::ReleaseBlock(pointer, detail::BlockOwner::GlobalNew);
    }

    /** @brief Allocates memory, and calls the new_handler and tries again if that fails, as the standard requires.
     * Throws if there is no handler. */
    [[nodiscard]] void *AllocateThrowing(std::size_t size, std::size_t alignment) {
        for (;;) {
            if (void *pointer = TrackedAlloc(size, alignment)) {
                return pointer;
            }

            const std::new_handler handler = std::get_new_handler();
            if (nullptr == handler) {
                throw std::bad_alloc();
            }
            handler();
        }
    }

    /** @brief Allocates memory, and returns nullptr on failure instead of throwing. */
    [[nodiscard]] void *AllocateNoThrow(std::size_t size, std::size_t alignment) noexcept {
        for (;;) {
            if (void *pointer = TrackedAlloc(size, alignment)) {
                return pointer;
            }

            const std::new_handler handler = std::get_new_handler();
            if (nullptr == handler) {
                return nullptr;
            }

            // A new_handler may throw std::bad_alloc. Here, that counts as a failed allocation.
            try {
                handler();
            } catch (...) {
                return nullptr;
            }
        }
    }

    constexpr std::size_t kDefaultAlignment = __STDCPP_DEFAULT_NEW_ALIGNMENT__;

} // namespace

// ----------------------------------------------------------------------------------------------
// Replacement operator new (throwing / nothrow, single / array, default / over-aligned).
// ----------------------------------------------------------------------------------------------
void *operator new(std::size_t size) {
    return AllocateThrowing(size, kDefaultAlignment);
}

void *operator new[](std::size_t size) {
    return AllocateThrowing(size, kDefaultAlignment);
}

void *operator new(std::size_t size, std::align_val_t alignment) {
    return AllocateThrowing(size, static_cast<std::size_t>(alignment));
}

void *operator new[](std::size_t size, std::align_val_t alignment) {
    return AllocateThrowing(size, static_cast<std::size_t>(alignment));
}

void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
    return AllocateNoThrow(size, kDefaultAlignment);
}

void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
    return AllocateNoThrow(size, kDefaultAlignment);
}

void *operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept {
    return AllocateNoThrow(size, static_cast<std::size_t>(alignment));
}

void *operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept {
    return AllocateNoThrow(size, static_cast<std::size_t>(alignment));
}

// ----------------------------------------------------------------------------------------------
// The replacements for every form of operator delete: plain, sized, over-aligned and nothrow. All of them call
// TrackedFree and ignore the size and the alignment, because the header of the block contains everything they need.
// ----------------------------------------------------------------------------------------------
void operator delete(void *pointer) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer) noexcept {
    TrackedFree(pointer);
}

void operator delete(void *pointer, std::size_t) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer, std::size_t) noexcept {
    TrackedFree(pointer);
}

void operator delete(void *pointer, std::align_val_t) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer, std::align_val_t) noexcept {
    TrackedFree(pointer);
}

void operator delete(void *pointer, std::size_t, std::align_val_t) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer, std::size_t, std::align_val_t) noexcept {
    TrackedFree(pointer);
}

void operator delete(void *pointer, const std::nothrow_t &) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer, const std::nothrow_t &) noexcept {
    TrackedFree(pointer);
}

void operator delete(void *pointer, std::align_val_t, const std::nothrow_t &) noexcept {
    TrackedFree(pointer);
}

void operator delete[](void *pointer, std::align_val_t, const std::nothrow_t &) noexcept {
    TrackedFree(pointer);
}

#endif // VE_MEMORY_DISABLE_GLOBAL_NEW
