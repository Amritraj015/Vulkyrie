module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_device_selection;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;
import :internal.vulkan_types;

namespace Vulkyrie {

    /** @brief The physical device that the renderer runs on, and its capabilities. */
    struct SelectedDevice final {
        VkPhysicalDevice PhysicalDevice{ VK_NULL_HANDLE };
        VulkanDeviceCapabilities Capabilities{};
    };

    /** @brief The feature structures for `vkCreateDevice`. They are linked together, and all features start turned off.
     *
     * This can't be copied or moved, because each structure points to the next one. */
    struct DeviceFeatureChain final {
        VkPhysicalDeviceFeatures2 Core{};
        VkPhysicalDeviceVulkan11Features Vulkan11{};
        VkPhysicalDeviceVulkan12Features Vulkan12{};
        VkPhysicalDeviceVulkan13Features Vulkan13{};

        DeviceFeatureChain();

        VE_DELETE_MOVE_AND_COPY(DeviceFeatureChain);
    };

    /** @brief A feature that the engine can't run without. */
    struct RequiredDeviceFeature final {
        std::string_view Name;
        bool (*IsSupported)(const VulkanDeviceCapabilities &capabilities);
        VkBool32 &(*Toggle)(DeviceFeatureChain &chain);
    };

    /** @brief Lists every feature that the engine requires. All of them are turned on when the device is created.
     * @returns The table that `MissingRequirements` and `EnableRequiredFeatures` both use. */
    [[nodiscard]] std::span<const RequiredDeviceFeature> RequiredDeviceFeatures();

    /** @brief Turns on every required feature.
     * @param chain The structures to change. */
    void EnableRequiredFeatures(DeviceFeatureChain &chain);

    /** @brief Chooses the graphics, compute, transfer and present families from `queues.Families`.
     *
     * If the device has a family that supports both graphics and presenting, it is used for both.
     * @param queues The queue capabilities to update. */
    void AssignQueueFamilies(VulkanDeviceQueueCapabilities &queues);

    /** @brief Queries the capabilities of a physical device.
     * @param device The device to query.
     * @param surface The surface to present to, or null if there is none.
     * @returns The capabilities, or the error. Below Vulkan 1.3, they only contain the identity and the extensions. */
    [[nodiscard]] std::expected<VulkanDeviceCapabilities, StatusCode> QueryDevice(VkPhysicalDevice device, VkSurfaceKHR surface);

    /** @brief Lists every requirement that a device doesn't meet.
     * @param capabilities The device to check.
     * @param requirements What the engine needs.
     * @returns One name per missing requirement. It is empty if the device is suitable. */
    [[nodiscard]] RendererVector<std::string> MissingRequirements(const VulkanDeviceCapabilities &capabilities, const DeviceRequirements &requirements);

    /** @brief Calculates a score for a suitable device. Higher is better.
     *
     * The type of the device counts the most. Bonuses distinguish devices of the same type, and the amount of memory
     * decides if they are still equal.
     * @param capabilities The device to rate.
     * @returns The score. It doesn't say whether the device meets the requirements. */
    [[nodiscard]] u64 ScoreDevice(const VulkanDeviceCapabilities &capabilities);

    /** @brief Chooses the device with the highest score among those that meet the requirements. It logs why the others
     * were rejected.
     * @param candidates The devices to choose from.
     * @param requirements What the engine needs.
     * @param nameFilter Only devices whose name contains this text are considered, ignoring case. If it is empty, every
     * device is considered.
     * @returns The index of the chosen device. It is empty if no device meets the requirements. */
    [[nodiscard]] std::optional<usize>
    ChooseDevice(std::span<const VulkanDeviceCapabilities> candidates, const DeviceRequirements &requirements, std::string_view nameFilter);

    /** @brief Finds the physical device to run on.
     * @param instance The Vulkan instance.
     * @param surface The surface to present to, or null if there is none.
     * @param requirements What the engine needs.
     * @param nameFilter Only devices whose name contains this text are considered, ignoring case. If it is empty, every
     * device is considered.
     * @returns The device and its capabilities, or the error. */
    [[nodiscard]] std::expected<SelectedDevice, StatusCode>
    SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface, const DeviceRequirements &requirements, std::string_view nameFilter);

    /** @brief Returns whether a tool that reads the labels in command lists is attached, such as RenderDoc or the
     * validation layer.
     * @param device The device.
     * @returns True if there is one, or if the driver can't tell. */
    [[nodiscard]] bool HasLabelReader(VkPhysicalDevice device);

} // namespace Vulkyrie
