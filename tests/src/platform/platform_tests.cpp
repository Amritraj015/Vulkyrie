#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.platform.platform;

using namespace Vulkyrie;

TEST_CASE("Platform::GetExecutableDirectory - returns the folder that holds the program", "[platform]") {
    const std::filesystem::path &directory = Platform::GetExecutableDirectory();

    REQUIRE(directory.is_absolute());
    REQUIRE(std::filesystem::equivalent(directory, VULKYRIE_TESTS_DIRECTORY));
}

TEST_CASE("Platform::GetExecutableDirectory - returns the same object every time", "[platform]") {
    REQUIRE(&Platform::GetExecutableDirectory() == &Platform::GetExecutableDirectory());
}
