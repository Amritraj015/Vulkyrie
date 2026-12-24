module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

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

TEST_CASE("VulkanContext - the first failure sticks", "[vulkan][vulkancontext]") {
    const DeviceStatus failure =
        GENERATE(DeviceStatus::Lost, DeviceStatus::OutOfDeviceMemory, DeviceStatus::OutOfHostMemory, DeviceStatus::ValidationFailed, DeviceStatus::Unknown);

    VulkanContext context(DeviceCreationInfo{});
    REQUIRE_FALSE(context.DeviceLost());

    context.SetDeviceStatus(failure);
    REQUIRE(context.DeviceLost());

    context.SetDeviceStatus(DeviceStatus::Ok);
    REQUIRE(context.DeviceLost());

    context.MarkDeviceLost();
    REQUIRE(context.GetDeviceStatus() == failure);
}

TEST_CASE("VulkanContext - a status that isn't a failure can change", "[vulkan][vulkancontext]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.GetDeviceStatus() == DeviceStatus::Uninitialized);

    context.SetDeviceStatus(DeviceStatus::Timeout);
    REQUIRE_FALSE(context.DeviceLost());

    context.SetDeviceStatus(DeviceStatus::Ok);
    REQUIRE_FALSE(context.DeviceLost());
    REQUIRE(context.GetDeviceStatus() == DeviceStatus::Ok);

    context.MarkDeviceLost();
    REQUIRE(context.DeviceLost());
    REQUIRE(context.GetDeviceStatus() == DeviceStatus::Lost);
}
