module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

export module tests.vulkan.gpu_test_support;

import std;
import tests.support.test_options;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.rhi.device_creation_info;

export namespace Vulkyrie::Tests {

    /** @brief A SPIR-V module with three entry points that do nothing: `vertexMain`, `fragmentMain` and `computeMain`.
     * None of them is called `main`. If a pipeline ignores the `EntryPoint` of its module, the validation layer
     * therefore reports an error. */
    inline constexpr std::array<u32, 70> kShaderCode{
        0x07230203, 0x00010600, 0x00070000, 0x00000009, 0x00000000, 0x00020011, 0x00000001, 0x0003000E, 0x00000000, 0x00000001, 0x0006000F, 0x00000000,
        0x00000001, 0x74726576, 0x614D7865, 0x00006E69, 0x0007000F, 0x00000004, 0x00000002, 0x67617266, 0x746E656D, 0x6E69614D, 0x00000000, 0x0006000F,
        0x00000005, 0x00000003, 0x706D6F63, 0x4D657475, 0x006E6961, 0x00030010, 0x00000002, 0x00000007, 0x00060010, 0x00000003, 0x00000011, 0x00000001,
        0x00000001, 0x00000001, 0x00020013, 0x00000004, 0x00030021, 0x00000005, 0x00000004, 0x00050036, 0x00000004, 0x00000001, 0x00000000, 0x00000005,
        0x000200F8, 0x00000006, 0x000100FD, 0x00010038, 0x00050036, 0x00000004, 0x00000002, 0x00000000, 0x00000005, 0x000200F8, 0x00000007, 0x000100FD,
        0x00010038, 0x00050036, 0x00000004, 0x00000003, 0x00000000, 0x00000005, 0x000200F8, 0x00000008, 0x000100FD, 0x00010038,
    };

    /** @brief Returns the default settings with the GPU that `--device` names. Every test that uses Vulkan starts with
     * these. */
    [[nodiscard]] DeviceCreationInfo MakeTestDeviceInfo() {
        return DeviceCreationInfo{ .DeviceName = TestOptions::sDeviceName };
    }

    /** @brief Skips the test if Vulkan couldn't be initialized because the machine has no driver or no suitable GPU.
     * Any other failure is a bug. This function then returns, and the test must check the status itself.
     * @param status The result of the initialization. */
    void SkipWithoutGpu(StatusCode status) {
        switch (status) {
            case StatusCode::FailedToInitializeVolk:
                SKIP("The Vulkan loader isn't installed.");

            case StatusCode::FailedToCreateVulkanInstance: {
                // Try again with the lowest possible requirements, so that the test is only skipped if there is really
                // no driver.
                VkInstanceCreateInfo info{};
                info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
                VkInstance instance = VK_NULL_HANDLE;

                if (VK_ERROR_INCOMPATIBLE_DRIVER == vkCreateInstance(&info, nullptr, &instance)) SKIP("No Vulkan driver.");
                break;
            }

            case StatusCode::NoPhysicalDevicesFound:
            case StatusCode::NoSuitablePhysicalDeviceFound:
                SKIP("No suitable GPU.");

            default:
                break;
        }
    }

} // namespace Vulkyrie::Tests
