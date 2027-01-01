module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.memory.memory_scope;

import std;
import vulkyrie.memory.memory_tag;

// NOTE: Most engine files import this module, because `VE_MEMORY_SCOPE` needs it, so it must stay small. It may only
// import `memory_tag`. It must not import `memory_tracker` or include `<atomic>`, because the stack of scopes only
// stores tags and never touches the byte counters. Nothing in this namespace is exported, so importers can't use it.
namespace Vulkyrie {

    namespace detail {

        /** @brief The maximum nesting depth of `VE_MEMORY_SCOPE` on one thread. */
        inline constexpr std::size_t kMemoryScopeStackCapacity = 32;

        /** @brief The stack of active memory tags of each thread.
         *
         * It must be constant-initialized, so that it is valid before any constructor of a global runs, because those
         * constructors may already allocate memory. It must also never allocate memory itself, because the global
         * `operator new` reads it. */
        struct MemoryScopeStack {
            MemoryTag Tags[kMemoryScopeStackCapacity];
            std::uint32_t Depth;
        };

        inline thread_local constinit MemoryScopeStack tMemoryScopeStack{};

        // This declaration makes the linker include `global_new_delete.cpp`, even though that file is in the static
        // library `vulkyrie_memory`, which must contain both files. Every importer runs the initializer of this module,
        // which calls the function. The linker must therefore include the object file that defines it, and that file
        // also contains the replacements of `operator new` and `delete`.
        //
        // `extern "C++"` is needed because that file doesn't belong to this module. Without it, the declaration would
        // belong to the module and have a different symbol name, and linking would fail.
        extern "C++" int ForceLinkGlobalNewDelete();
        [[maybe_unused]] inline int gForceLinkGlobalNewDelete = ForceLinkGlobalNewDelete();

    } // namespace detail

} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Pushes a memory tag onto the scope stack of the calling thread.
     * @param tag The subsystem that the following allocations count for.
     */
    inline void PushMemoryTag(MemoryTag tag) {
        auto &stack = detail::tMemoryScopeStack;

        if (stack.Depth < detail::kMemoryScopeStackCapacity) {
            stack.Tags[stack.Depth] = tag;
        }

        // Always increment, even if the stack is full, so that every push still has a matching pop.
        ++stack.Depth;
    }

    /** @brief Removes the top memory tag from the scope stack of the calling thread. */
    inline void PopMemoryTag() {
        auto &stack = detail::tMemoryScopeStack;

        if (stack.Depth > 0) {
            --stack.Depth;
        }
    }

    /** @brief Returns the memory tag that is currently active on the calling thread.
     * @returns The innermost tag, or `MemoryTag::Untagged` if no scope is active.
     */
    [[nodiscard]] inline MemoryTag CurrentMemoryTag() {
        const auto &stack = detail::tMemoryScopeStack;
        const std::uint32_t effectiveDepth =
            stack.Depth <= detail::kMemoryScopeStackCapacity ? stack.Depth : static_cast<std::uint32_t>(detail::kMemoryScopeStackCapacity);

        return effectiveDepth == 0 ? MemoryTag::Untagged : stack.Tags[effectiveDepth - 1];
    }

    /** @brief An RAII guard. All allocations of this thread during its lifetime count for one subsystem. Use the macro
     * `VE_MEMORY_SCOPE(tag)` instead of creating a guard directly. */
    class MemoryScope {
    public:
        /** @brief Pushes `tag` onto the scope stack of the current thread.
         * @param tag The subsystem that the allocations count for while this object exists.
         */
        VE_INLINE explicit MemoryScope(MemoryTag tag) {
            PushMemoryTag(tag);
        }

        VE_INLINE ~MemoryScope() {
            PopMemoryTag();
        }

        // The guard can't be copied or moved, because it belongs to the block in which it was created.
        VE_DELETE_MOVE_AND_COPY(MemoryScope);
    };

} // namespace Vulkyrie
