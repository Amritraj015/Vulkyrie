module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.core.logger;

import std;

using namespace Vulkyrie;

TEST_CASE("Log call sites render as \"<file> (<line>): \"", "[core][logger]") {
    // Resolved at compile time - a log call must not pay to walk the absolute path __FILE__ expands to.
    STATIC_REQUIRE(FileNameFromPath("/home/user/vulkyrie/engine/src/core/logger.cpp") == "logger.cpp");
    STATIC_REQUIRE(FileNameFromPath("C:\\vulkyrie\\engine\\logger.cpp") == "logger.cpp");
    STATIC_REQUIRE(FileNameFromPath("logger.cpp") == "logger.cpp");

    std::array<char, 64> buffer{};
    const std::size_t written = FormatSiteToBuffer(buffer.data(), buffer.size(), "logger.cpp", 42);

    REQUIRE(std::string_view(buffer.data(), written) == "logger.cpp (42): ");

    // A buffer too small to hold the site truncates rather than overrunning, matching how the message itself
    // behaves - the sinks share one bounded-write mechanism.
    std::array<char, 8> tiny{};
    const std::size_t clipped = FormatSiteToBuffer(tiny.data(), tiny.size(), "a_very_long_file_name.cpp", 1234);

    REQUIRE(clipped == tiny.size());
}
