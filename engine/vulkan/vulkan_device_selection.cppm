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

    /** @brief The physical device the renderer runs on, with its normalized capabilities. */
    struct SelectedDevice final {
        VkPhysicalDevice PhysicalDevice{ VK_NULL_HANDLE };
        VulkanDeviceCapabilities Capabilities{};
    };

    /** @brief The feature structures passed to `vkCreateDevice`, linked together and all off.
     *
     * Pinned in place: each structure points at the next one. */
    struct DeviceFeatureChain final {
        VkPhysicalDeviceFeatures2 Core{};
        VkPhysicalDeviceVulkan11Features Vulkan11{};
        VkPhysicalDeviceVulkan12Features Vulkan12{};
        VkPhysicalDeviceVulkan13Features Vulkan13{};

        DeviceFeatureChain();

        VE_DELETE_MOVE_AND_COPY(DeviceFeatureChain);
    };

    /** @brief One feature the engine can't run without. */
    struct RequiredDeviceFeature final {
        std::string_view Name;
        bool (*IsSupported)(const VulkanDeviceCapabilities &capabilities);
        VkBool32 &(*Toggle)(DeviceFeatureChain &chain);
    };

    /** @brief Lists every feature the engine requires, which is also every feature it turns on.
     * @returns The table that `MissingRequirements` and `EnableRequiredFeatures` both read. */
    [[nodiscard]] std::span<const RequiredDeviceFeature> RequiredDeviceFeatures();

    /** @brief Turns on every required feature.
     * @param chain The structures to write to. */
    void EnableRequiredFeatures(DeviceFeatureChain &chain);

    /** @brief Picks the graphics, compute, transfer and present families from `queues.Families`.
     *
     * Graphics and present share a family whenever the device has one that does both.
     * @param queues The queue capabilities to update. */
    void AssignQueueFamilies(VulkanDeviceQueueCapabilities &queues);

    /** @brief Asks the driver what a physical device can do.
     * @param device The device to query.
     * @param surface The surface to present to, or null when there is none.
     * @returns The capabilities, holding only the identity and extensions below Vulkan 1.3, or the error. */
    [[nodiscard]] std::expected<VulkanDeviceCapabilities, StatusCode> QueryDevice(VkPhysicalDevice device, VkSurfaceKHR surface);

    /** @brief Names everything a device lacks.
     * @param capabilities The device to check.
     * @param requirements What the engine needs.
     * @returns One name per unmet requirement; empty if the device is suitable. */
    [[nodiscard]] RendererVector<std::string> MissingRequirements(const VulkanDeviceCapabilities &capabilities, const DeviceRequirements &requirements);

    /** @brief Ranks a suitable device; higher is better.
     *
     * Device class dominates. The bonuses separate devices of one class, and memory separates the ones still tied.
     * @param capabilities The device to rank.
     * @returns The score. It says nothing about whether the device meets the requirements. */
    [[nodiscard]] u64 ScoreDevice(const VulkanDeviceCapabilities &capabilities);

    /** @brief Picks the highest scoring device that meets the requirements, and logs why the others were rejected.
     * @param candidates The devices to choose from.
     * @param requirements What the engine needs.
     * @param nameFilter Considers only devices whose name contains this, ignoring case. Empty matches every device.
     * @returns The index of the chosen device, or nothing if none qualifies. */
    [[nodiscard]] std::optional<usize>
    ChooseDevice(std::span<const VulkanDeviceCapabilities> candidates, const DeviceRequirements &requirements, std::string_view nameFilter);

    /** @brief Finds the physical device to run on.
     * @param instance The instance to enumerate.
     * @param surface The surface to present to, or null when there is none.
     * @param requirements What the engine needs.
     * @param nameFilter Considers only devices whose name contains this, ignoring case. Empty matches every device.
     * @returns The device and its capabilities, or the error. */
    [[nodiscard]] std::expected<SelectedDevice, StatusCode>
    SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface, const DeviceRequirements &requirements, std::string_view nameFilter);

    /** @brief Returns whether a tool that reads labels in command lists is attached, such as RenderDoc or the validation layer.
     * @param device The device.
     * @returns True also if the driver can't tell. */
    [[nodiscard]] bool HasLabelReader(VkPhysicalDevice device);

} // namespace Vulkyrie
