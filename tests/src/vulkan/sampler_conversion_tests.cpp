module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.resource_types;

using namespace Vulkyrie;

TEST_CASE("ToVkFilter - maps every filter", "[vulkan][samplerconversion]") {
    CHECK(ToVkFilter(Filter::Nearest) == VK_FILTER_NEAREST);
    CHECK(ToVkFilter(Filter::Linear) == VK_FILTER_LINEAR);
}

TEST_CASE("ToVkSamplerMipmapMode - maps every mipmap mode", "[vulkan][samplerconversion]") {
    CHECK(ToVkSamplerMipmapMode(MipmapMode::Nearest) == VK_SAMPLER_MIPMAP_MODE_NEAREST);
    CHECK(ToVkSamplerMipmapMode(MipmapMode::Linear) == VK_SAMPLER_MIPMAP_MODE_LINEAR);
}

TEST_CASE("ToVkSamplerAddressMode - maps every address mode", "[vulkan][samplerconversion]") {
    CHECK(ToVkSamplerAddressMode(AddressMode::Repeat) == VK_SAMPLER_ADDRESS_MODE_REPEAT);
    CHECK(ToVkSamplerAddressMode(AddressMode::MirroredRepeat) == VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
    CHECK(ToVkSamplerAddressMode(AddressMode::ClampToEdge) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    CHECK(ToVkSamplerAddressMode(AddressMode::ClampToBorder) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER);
}

TEST_CASE("ToVkBorderColor - maps every border color", "[vulkan][samplerconversion]") {
    CHECK(ToVkBorderColor(BorderColor::TransparentBlack) == VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK);
    CHECK(ToVkBorderColor(BorderColor::OpaqueBlack) == VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK);
    CHECK(ToVkBorderColor(BorderColor::OpaqueWhite) == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE);
}
