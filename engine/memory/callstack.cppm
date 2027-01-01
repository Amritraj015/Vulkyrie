module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.memory.memory_tracker:internal.callstack;

import std;
import vulkyrie.memory.memory_record;

namespace Vulkyrie {

    /** @brief A captured callstack. It is small enough to be stored in each allocation record. */
    struct Callstack {
    public:
        /** @brief The captured return addresses, starting with the innermost frame. */
        std::array<void *, VE_MEMORY_CALLSTACK_DEPTH> Frames{};

        /** @brief Number of valid entries in `Frames`. */
        std::uint32_t FrameCount = 0;

        /** @brief A hash of the frames and their order, which groups allocations by call site. It is zero if nothing
         * was captured. */
        std::uint64_t Hash = 0;
    };

    /** @brief Captures the callstack of the calling thread, without the innermost frames.
     *
     * The result is empty if `VE_MEMORY_CALLSTACKS` is off. This function is safe to call during an allocation. A guard
     * makes sure that allocations made by the platform's own capture functions aren't captured again.
     *
     * @param skipFrames The number of innermost frames to leave out, so that the callstacks don't all start with the
     * functions of the allocator.
     * @returns The captured callstack. It is empty if capturing is turned off or not available. */
    [[nodiscard]] Callstack CaptureCallstack(std::uint32_t skipFrames = 0);

    /** @brief Converts a captured callstack to readable text.
     *
     * The quality of the names depends on the build. On Linux, function names require `-rdynamic` or a binary that
     * isn't stripped. Inlined frames never appear. The addresses are always printed, so `addr2line` can still resolve a
     * callstack without names.
     *
     * @param callstack The callstack to convert.
     * @returns One line per frame, or an empty string if the callstack has no frames. */
    [[nodiscard]] std::string FormatCallstack(const Callstack &callstack);

    /** @brief Returns whether the build can capture callstacks. Callers can use it to explain why a report is empty. */
    [[nodiscard]] constexpr bool CallstacksEnabled() {
        return VE_MEMORY_CALLSTACKS != 0;
    }

} // namespace Vulkyrie
