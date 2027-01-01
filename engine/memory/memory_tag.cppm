module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.memory.memory_tag;

import std;

// NOTE: Most engine files import this module, directly or through `memory_scope`, so it must not import anything.
export namespace Vulkyrie {

    /** @brief The engine subsystem that an allocation counts for. The values start at 0 and have no gaps, so a tag can
     * be used as an index into the tracker's array of counters. */
    enum class MemoryTag : std::uint32_t {
#define X(name) name,
        VE_MEMORY_TAGS(X)
#undef X
    };

    /** @brief The number of distinct `MemoryTag` values. */
    inline constexpr std::uint32_t MemoryTagCount = []() constexpr {
        std::uint32_t count = 0;
#define X(name) ++count;
        VE_MEMORY_TAGS(X)
#undef X
        return count;
    }();

    /** @brief The name of each `MemoryTag`, indexed by the value of the enum. */
    inline constexpr std::array<std::string_view, MemoryTagCount> MemoryTagNames{
#define X(name) #name,
        VE_MEMORY_TAGS(X)
#undef X
    };

    /** @brief Returns the name of a memory tag.
     * @param tag The memory tag to name.
     * @returns The name of the tag, such as "Physics", or "Invalid" if the tag is out of range.
     */
    [[nodiscard]] constexpr std::string_view MemoryTagName(MemoryTag tag) {
        const auto index = static_cast<std::size_t>(tag);
        return index < MemoryTagNames.size() ? MemoryTagNames[index] : std::string_view{ "Invalid" };
    }

} // namespace Vulkyrie
