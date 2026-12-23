module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.memory.memory_tracker;

import std;

using namespace Vulkyrie;

TEST_CASE("MemoryTracker - Callstack formatting is safe on an empty stack", "[memory][deep]") {
    const Callstack empty{};

    REQUIRE(FormatCallstack(empty).empty());

    const Callstack captured = CaptureCallstack();

    if (CallstacksEnabled()) {
        REQUIRE(captured.FrameCount > 0);
        REQUIRE(captured.Hash != 0);
        REQUIRE_FALSE(FormatCallstack(captured).empty());
    } else {
        REQUIRE(captured.FrameCount == 0);
        REQUIRE(captured.Hash == 0);
    }
}
