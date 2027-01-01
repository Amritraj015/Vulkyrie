// The logger must never allocate heap memory, for two reasons:
// - The global operators new and delete, which the memory tracker replaces, report errors through the logger.
// - The memory report at shutdown must not change the numbers that it prints.
//
// These tests check that with the memory tracker itself.

#include "vulkyrie_macros.hpp"

#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.core.logger;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] i64 TotalAllocatedAcrossAllTags() {
        i64 total = 0;
        for (std::uint32_t index = 0; index < MemoryTagCount; ++index) {
            total += MemoryTracker::TotalAllocated(static_cast<MemoryTag>(index));
        }
        return total;
    }

    [[nodiscard]] i64 LiveAllocationsAcrossAllTags() {
        i64 total = 0;
        for (std::uint32_t index = 0; index < MemoryTagCount; ++index) {
            total += MemoryTracker::LiveAllocations(static_cast<MemoryTag>(index));
        }
        return total;
    }

} // namespace

TEST_CASE("Console log sink formats and logs without heap allocation", "[core][logger]") {
    REQUIRE(Logger::InitializeLogger(LoggerType::Console) == StatusCode::Successful);

    // Write one line first. The first write to stdout may make the C library allocate its buffers. It uses malloc,
    // which the tracker doesn't see, but that shouldn't be part of the measurement anyway.
    Logger::Log(LogLevel::Info, VE_LOG_SITE, "logger allocation test: warm-up");

    const i64 allocatedBefore = TotalAllocatedAcrossAllTags();
    const i64 liveBefore = LiveAllocationsAcrossAllTags();

    // This is a typical formatted message. It has the same format as a row of the memory report.
    Logger::Log(LogLevel::Info, VE_LOG_SITE, "{:<12}{:>14}{:>14}", std::string_view{ "Subsystem" }, i64{ 123456 }, i64{ 789 });

    // This message is longer than the 512-byte stack buffer of the sink, so it is cut off.
    Logger::Log(LogLevel::Info, VE_LOG_SITE, "{:>600}", std::string_view{ "(truncation test)" });

    REQUIRE(TotalAllocatedAcrossAllTags() == allocatedBefore);
    REQUIRE(LiveAllocationsAcrossAllTags() == liveBefore);
}
