module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.memory.memory_scope;

import std;
import vulkyrie.memory.memory_tag;

// NOTE: Most engine files import this module (`VE_MEMORY_SCOPE` needs it), so it must stay lightweight: it imports
// only `memory_tag`, and must NOT import `memory_tracker` or include `<atomic>` (the scope stack only tracks the
// *current tag*, never the byte counters).
// Not exported: importers can't name anything in here.
namespace Vulkyrie {

    namespace detail {

        /** @brief Maximum nesting depth of `VE_MEMORY_SCOPE`s on a single thread. */
        inline constexpr std::size_t kMemoryScopeStackCapacity = 32;

        /** @brief Per-thread stack of active memory tags. Trivially/constant-initialized so it is
         * valid before any dynamic initialization runs (allocations from other globals' constructors
         * are still attributable) and allocation-free (the global `operator new` reads it, so it must
         * never itself allocate). */
        struct MemoryScopeStack {
            MemoryTag Tags[kMemoryScopeStackCapacity];
            std::uint32_t Depth;
        };

        inline thread_local constinit MemoryScopeStack tMemoryScopeStack{};

        // Anchor forcing the `global_new_delete.cpp` translation unit to be linked even out of the
        // `vulkyrie_memory` static library, which must hold both files. Every importer runs this module's
        // initializer, which calls the function, so the linker must pull in the object file that defines it —
        // which also carries the `operator new`/`delete` replacements. `extern "C++"` because that file is
        // outside this module: without it the declaration belongs to the module, its symbol name changes, and
        // the link fails.
        extern "C++" int ForceLinkGlobalNewDelete();
        [[maybe_unused]] inline int gForceLinkGlobalNewDelete = ForceLinkGlobalNewDelete();

    } // namespace detail

} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Pushes a memory tag onto the calling thread's scope stack.
     * @param tag The subsystem tag to attribute subsequent allocations to.
     */
    inline void PushMemoryTag(MemoryTag tag) {
        auto &stack = detail::tMemoryScopeStack;

        if (stack.Depth < detail::kMemoryScopeStackCapacity) {
            stack.Tags[stack.Depth] = tag;
        }

        // Always increment (even past capacity) so the matching Pop stays balanced.
        ++stack.Depth;
    }

    /** @brief Pops the top memory tag off the calling thread's scope stack. */
    inline void PopMemoryTag() {
        auto &stack = detail::tMemoryScopeStack;

        if (stack.Depth > 0) {
            --stack.Depth;
        }
    }

    /** @brief Returns the memory tag currently in effect on the calling thread.
     * @returns The innermost active tag, or `MemoryTag::Untagged` if no scope is active.
     */
    [[nodiscard]] inline MemoryTag CurrentMemoryTag() {
        const auto &stack = detail::tMemoryScopeStack;
        const std::uint32_t effectiveDepth =
            stack.Depth <= detail::kMemoryScopeStackCapacity ? stack.Depth : static_cast<std::uint32_t>(detail::kMemoryScopeStackCapacity);

        return effectiveDepth == 0 ? MemoryTag::Untagged : stack.Tags[effectiveDepth - 1];
    }

    /** @brief RAII guard that attributes all allocations made within its lifetime to a subsystem.
     * Prefer the `VE_MEMORY_SCOPE(tag)` macro over constructing this directly. */
    class MemoryScope {
    public:
        /** @brief Pushes `tag` onto the current thread's scope stack.
         * @param tag The subsystem tag to attribute allocations to for this scope's lifetime.
         */
        VE_INLINE explicit MemoryScope(MemoryTag tag) {
            PushMemoryTag(tag);
        }

        VE_INLINE ~MemoryScope() {
            PopMemoryTag();
        }

        // Non-copyable and non-movable: the guard is strictly tied to its stack frame.
        VE_DELETE_MOVE_AND_COPY(MemoryScope);
    };

} // namespace Vulkyrie
