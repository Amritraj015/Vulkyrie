#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

import std;
import tests.memory.memory_test_support;
import vulkyrie.memory.allocators.tracked_std_allocator;
import vulkyrie.memory.allocators.untracked_allocator;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.memory.memory_scope;
import vulkyrie.memory.memory_tag;

using namespace Vulkyrie;
using namespace Vulkyrie::MemoryTests;

TEST_CASE("TrackedStdAllocator - Container storage is charged to the allocator's tag", "[memory][allocator][std]") {
    constexpr auto TAG = MemoryTag::Platform;
    constexpr std::size_t ELEMENTS = 4096;

    const i64 taggedBefore = MemoryTracker::TotalAllocated(TAG);
    const i64 ambientBefore = MemoryTracker::TotalAllocated(MemoryTag::Assets);

    {
        // The current scope deliberately has a different tag. With a normal allocator, this memory would count for
        // Assets. This allocator has its own tag, so it must count for Platform.
        VE_MEMORY_SCOPE(MemoryTag::Assets);

        TrackedVector<u64, TAG> values;
        values.reserve(ELEMENTS);

        for (u64 i = 0; i < ELEMENTS; ++i) {
            values.push_back(i);
        }

        REQUIRE(values.size() == ELEMENTS);
        REQUIRE(values.back() == ELEMENTS - 1);
    }

    if (!GlobalNewOverrideActive()) {
        SUCCEED("Global new override disabled in this build; attribution cannot be observed.");
        return;
    }

    const i64 taggedGrowth = MemoryTracker::TotalAllocated(TAG) - taggedBefore;
    const i64 ambientGrowth = MemoryTracker::TotalAllocated(MemoryTag::Assets) - ambientBefore;

    REQUIRE(taggedGrowth >= static_cast<i64>(ELEMENTS * sizeof(u64)));
    REQUIRE(ambientGrowth < static_cast<i64>(ELEMENTS * sizeof(u64)));

    // This is normal tracked memory, so all of it must be counted as freed after the vector was destroyed.
    REQUIRE(MemoryTracker::TotalFreed(TAG) >= static_cast<i64>(ELEMENTS * sizeof(u64)));
}

TEST_CASE("TrackedStdAllocator - Node-based containers rebind correctly", "[memory][allocator][std]") {
    constexpr auto TAG = MemoryTag::ThirdParty;

    const i64 before = MemoryTracker::TotalAllocated(TAG);

    {
        // unordered_map allocates nodes and not pairs, so it converts the allocator to another type with rebind. The
        // tag must stay the same.
        TrackedUnorderedMap<i32, std::string, TAG> map;

        for (i32 i = 0; i < 256; ++i) {
            map.emplace(i, "value" + std::to_string(i));
        }

        REQUIRE(map.size() == 256);
        REQUIRE(map.at(42) == "value42");
        REQUIRE(map.contains(255));
        REQUIRE_FALSE(map.contains(256));

        if (GlobalNewOverrideActive()) {
            REQUIRE(MemoryTracker::TotalAllocated(TAG) > before);
        }
    }
}

TEST_CASE("TrackedStdAllocator - Tracked strings behave like std::string", "[memory][allocator][std]") {
    constexpr auto TAG = MemoryTag::Core;

    TrackedString<TAG> text = "frame graph";
    text += " allocator";

    REQUIRE(text == "frame graph allocator");
    REQUIRE(text.size() == 21);

    // This is too long for the buffer inside of the string, so the string must use the allocator.
    const i64 before = MemoryTracker::TotalAllocated(TAG);
    TrackedString<TAG> big(4096, 'x');

    REQUIRE(big.size() == 4096);
    REQUIRE(big.front() == 'x');
    REQUIRE(big.back() == 'x');

    if (GlobalNewOverrideActive()) {
        REQUIRE(MemoryTracker::TotalAllocated(TAG) > before);
    }
}

TEST_CASE("UntrackedAllocator - Storage bypasses the tracker entirely", "[memory][allocator][std]") {
    constexpr std::size_t ELEMENTS = 8192;

    const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Untagged);
    const i64 physicsBefore = MemoryTracker::TotalAllocated(MemoryTag::Physics);

    {
        VE_MEMORY_SCOPE(MemoryTag::Physics);

        std::vector<u64, UntrackedAllocator<u64>> values;
        values.reserve(ELEMENTS);

        for (u64 i = 0; i < ELEMENTS; ++i) {
            values.push_back(i);
        }

        REQUIRE(values.size() == ELEMENTS);
        REQUIRE(values.back() == ELEMENTS - 1);
    }

    // This memory must not appear under any tag. The tracker uses this allocator for its own data, so that it doesn't
    // track itself, which would also cause an endless recursion.
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Untagged) - before < static_cast<i64>(ELEMENTS * sizeof(u64)));
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Physics) - physicsBefore < static_cast<i64>(ELEMENTS * sizeof(u64)));
}

TEST_CASE("UntrackedAllocator - Over-aligned types are honoured", "[memory][allocator][std]") {
    struct alignas(64) Wide {
        u64 Values[8];
    };

    UntrackedAllocator<Wide> allocator;
    Wide *block = allocator.allocate(4);

    REQUIRE(block != nullptr);
    REQUIRE(reinterpret_cast<uintptr_t>(block) % 64 == 0);

    allocator.deallocate(block, 4);
}
