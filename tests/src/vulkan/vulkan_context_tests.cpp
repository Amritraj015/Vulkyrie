module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;

// This is the state after Initialize() didn't find a suitable device. No device functions are loaded yet.
TEST_CASE("VulkanContext - can be destroyed without a device", "[vulkan][vulkancontext]") {
    std::optional<VulkanContext> context;
    context.emplace(DeviceCreationInfo{});

    REQUIRE_FALSE(context->ContextCreated());
    REQUIRE(context->Device() == VK_NULL_HANDLE);

    context.reset();
    REQUIRE_FALSE(context.has_value());
}

TEST_CASE("VulkanContext - stays lost once marked", "[vulkan][vulkancontext]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE_FALSE(context.DeviceLost());

    context.MarkDeviceLost();
    REQUIRE(context.DeviceLost());

    context.MarkDeviceLost();
    REQUIRE(context.DeviceLost());
}

TEST_CASE("VulkanContext - many threads can mark the device lost at once", "[vulkan][vulkancontext]") {
    constexpr u32 kThreads = 16;

    VulkanContext context(DeviceCreationInfo{});
    std::barrier start{ kThreads };
    std::atomic<u32> sawLost{ 0 };

    {
        std::vector<std::jthread> threads;

        for (u32 i = 0; i < kThreads; ++i) {
            threads.emplace_back([&] {
                start.arrive_and_wait();
                context.MarkDeviceLost();
                sawLost += context.DeviceLost() ? 1U : 0U;
            });
        }
    }

    REQUIRE(sawLost.load() == kThreads);
    REQUIRE(context.DeviceLost());
}
