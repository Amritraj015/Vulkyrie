module;

#include "vulkyrie_macros.hpp"

export module tests.memory.memory_test_support;

import std;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;

// Helpers for the memory tests. Some configurations deliberately leave out parts of the memory library. A test that
// needs such a part should be skipped there and not fail.
export namespace Vulkyrie::MemoryTests {

    /** @brief Returns whether the operator new of the engine is installed. Without it, the counters and the table of
     * all allocations stay empty.
     *
     * There are two reasons why it could be missing. `VE_MEMORY_DISABLE_GLOBAL_NEW` leaves it out, so that it doesn't
     * conflict with ASan or Valgrind. The linker could also drop the file that contains it, which the anchor in
     * `memory_scope.cppm` prevents. This function therefore tries an allocation and doesn't only check the macro.
     *
     * @returns True if an allocation changes the counters. */
    [[nodiscard]] inline bool GlobalNewOverrideActive() {
        // The result can't change while the program runs, and checking it allocates memory, so only do that once.
        static const bool active = [] {
            constexpr auto PROBE_TAG = MemoryTag::Untagged;
            constexpr std::size_t PROBE_SIZE = 4096;

            const i64 before = MemoryTracker::TotalAllocated(PROBE_TAG);

            VE_MEMORY_SCOPE(PROBE_TAG);
            auto *block = new std::byte[PROBE_SIZE];
            const bool moved = MemoryTracker::TotalAllocated(PROBE_TAG) > before;
            delete[] block;

            return moved;
        }();

        return active;
    }

} // namespace Vulkyrie::MemoryTests
