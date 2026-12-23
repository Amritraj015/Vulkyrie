module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;

// The state Initialize() leaves behind when no device is suitable: no device function is loaded yet.
TEST_CASE("VulkanContext - can be destroyed without a device", "[vulkan][vulkancontext]") {
    std::optional<VulkanContext> context;
    context.emplace(DeviceCreationInfo{});

    REQUIRE_FALSE(context->ContextCreated());
    REQUIRE(context->Device() == VK_NULL_HANDLE);

    context.reset();
    REQUIRE_FALSE(context.has_value());
}
