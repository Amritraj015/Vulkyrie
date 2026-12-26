module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

export module tests.vulkan.gpu_test_support;

import std;
import vulkyrie.core.status_codes;

export namespace Vulkyrie::Tests {

    /** @brief Skips the test if starting Vulkan failed because this machine has no driver or no suitable GPU. Any other failure is a bug,
     * so it returns and leaves that to the test.
     * @param status What starting returned. */
    void SkipWithoutGpu(StatusCode status) {
        switch (status) {
            case StatusCode::FailedToInitializeVolk:
                SKIP("The Vulkan loader isn't installed.");

            case StatusCode::FailedToCreateVulkanInstance: {
                // Asks again for the least possible, so that only a missing driver skips the test.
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
