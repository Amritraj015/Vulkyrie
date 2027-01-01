#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie.core.types.static_string;

using namespace Vulkyrie;

namespace {

    /** @brief Whether a `StaticString` can be created from this type of array. */
    template <const auto &Text>
    concept MakesStaticString = requires { typename std::integral_constant<std::size_t, StaticString{ Text }.Size()>; };

    constexpr char kName[]{ 'P', 'a', 's', 's', '\0' };
    constexpr char kEmpty[]{ '\0' };
    constexpr char kNoEnd[]{ 'P', 'a', 's', 's' };

} // namespace

TEST_CASE("StaticString - ends with a null character, which C functions need", "[core][staticstring]") {
    STATIC_REQUIRE(MakesStaticString<kName>);
    STATIC_REQUIRE(MakesStaticString<kEmpty>);
    STATIC_REQUIRE_FALSE(MakesStaticString<kNoEnd>);

    constexpr StaticString name = "Pass";
    REQUIRE(name.Size() == 4);
    REQUIRE(name.Data()[name.Size()] == '\0');
    REQUIRE(StaticString{ kName } == "Pass");
    REQUIRE(StaticString{}.Data()[0] == '\0');
}
