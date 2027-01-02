module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.function_override;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;

namespace {

    using Strings = std::vector<std::string>;

    [[nodiscard]] VulkanQueueFamilyCapabilities Family(u32 index, VkQueueFlags flags, bool present) {
        VulkanQueueFamilyCapabilities family{};
        family.FamilyIndex = index;
        family.Flags = flags;
        family.QueueCount = 1;
        family.SupportsGraphics = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
        family.SupportsCompute = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
        family.SupportsTransfer = flags != 0;
        family.SupportsPresent = present;
        return family;
    }

    [[nodiscard]] VulkanDeviceQueueCapabilities Queues(std::initializer_list<VulkanQueueFamilyCapabilities> families) {
        VulkanDeviceQueueCapabilities queues{};
        queues.Families.assign(families.begin(), families.end());
        AssignQueueFamilies(queues);
        return queues;
    }

    constexpr VkQueueFlags kGraphics = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    constexpr VkQueueFlags kCompute = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    constexpr VkQueueFlags kTransfer = VK_QUEUE_TRANSFER_BIT;

    /** @brief What the driver returns if it is asked for the attached tools. It contains the purposes of each tool, or
     * an error. */
    struct FakeTools final {
        static inline std::vector<VkToolPurposeFlags> sPurposes{};

        /** @brief The results of the two calls. The first call only returns the number of tools, and the second one
         * returns the tools themselves. */
        static inline VkResult sCountResult{ VK_SUCCESS };
        static inline VkResult sFillResult{ VK_SUCCESS };

        static VKAPI_ATTR VkResult VKAPI_CALL Get(VkPhysicalDevice, u32 *count, VkPhysicalDeviceToolProperties *tools) {
            if (nullptr == tools) {
                *count = static_cast<u32>(sPurposes.size());
                return sCountResult;
            }

            for (u32 i = 0; i < *count; ++i) {
                // A driver may ignore a structure whose type isn't set.
                if (VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TOOL_PROPERTIES == tools[i].sType && nullptr == tools[i].pNext) tools[i].purposes = sPurposes[i];
            }

            return sFillResult;
        }
    };

    /** @brief A Vulkan 1.3 driver that reports the features in `sVulkan12` and nothing else. */
    struct FakeDriver final {
        static inline VkPhysicalDeviceVulkan12Features sVulkan12{};

        static VKAPI_ATTR void VKAPI_CALL GetProperties(VkPhysicalDevice, VkPhysicalDeviceProperties *properties) {
            properties->apiVersion = VK_API_VERSION_1_3;
        }

        static VKAPI_ATTR void VKAPI_CALL GetProperties2(VkPhysicalDevice, VkPhysicalDeviceProperties2 *) {
        }

        static VKAPI_ATTR VkResult VKAPI_CALL GetExtensions(VkPhysicalDevice, const char *, u32 *count, VkExtensionProperties *) {
            *count = 0;
            return VK_SUCCESS;
        }

        static VKAPI_ATTR void VKAPI_CALL GetFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2 *features) {
            for (auto *node = static_cast<VkBaseOutStructure *>(features->pNext); nullptr != node; node = node->pNext) {
                if (VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES != node->sType) continue;

                auto *vulkan12 = reinterpret_cast<VkPhysicalDeviceVulkan12Features *>(node);
                void *next = vulkan12->pNext;
                *vulkan12 = sVulkan12;
                vulkan12->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
                vulkan12->pNext = next;
            }
        }

        static VKAPI_ATTR void VKAPI_CALL GetMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2 *) {
        }

        static VKAPI_ATTR void VKAPI_CALL GetQueueFamilies2(VkPhysicalDevice, u32 *count, VkQueueFamilyProperties2 *) {
            *count = 0;
        }
    };

    // This list is written out and not generated from RequiredDeviceFeatures(). If a row of that table is wrong, a test
    // therefore fails.
    struct FeatureCase final {
        std::string_view Name;
        void (*Remove)(VulkanDeviceCapabilities &);
        VkBool32 (*IsOn)(const DeviceFeatureChain &);
    };

    constexpr std::array kFeatureCases{
        FeatureCase{ "samplerAnisotropy",
                     [](VulkanDeviceCapabilities &c) { c.Features.SamplerAnisotropy = false; },
                     [](const DeviceFeatureChain &c) { return c.Core.features.samplerAnisotropy; } },
        FeatureCase{ "imageCubeArray",
                     [](VulkanDeviceCapabilities &c) { c.Features.ImageCubeArray = false; },
                     [](const DeviceFeatureChain &c) { return c.Core.features.imageCubeArray; } },
        FeatureCase{ "shaderSampledImageArrayDynamicIndexing",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.SampledImageDynamicIndexing = false; },
                     [](const DeviceFeatureChain &c) { return c.Core.features.shaderSampledImageArrayDynamicIndexing; } },
        FeatureCase{ "shaderStorageImageArrayDynamicIndexing",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.StorageImageDynamicIndexing = false; },
                     [](const DeviceFeatureChain &c) { return c.Core.features.shaderStorageImageArrayDynamicIndexing; } },
        FeatureCase{ "shaderInt64",
                     [](VulkanDeviceCapabilities &c) { c.Features.ShaderInt64 = false; },
                     [](const DeviceFeatureChain &c) { return c.Core.features.shaderInt64; } },
        FeatureCase{ "shaderDrawParameters",
                     [](VulkanDeviceCapabilities &c) { c.Features.ShaderDrawParameters = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan11.shaderDrawParameters; } },
        FeatureCase{ "descriptorIndexing",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.DescriptorIndexing = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.descriptorIndexing; } },
        FeatureCase{ "shaderSampledImageArrayNonUniformIndexing",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.SampledImageNonUniformIndexing = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.shaderSampledImageArrayNonUniformIndexing; } },
        FeatureCase{ "descriptorBindingPartiallyBound",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.PartiallyBound = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.descriptorBindingPartiallyBound; } },
        FeatureCase{ "descriptorBindingSampledImageUpdateAfterBind",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.UpdateAfterBindSampledImages = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.descriptorBindingSampledImageUpdateAfterBind; } },
        FeatureCase{ "descriptorBindingStorageImageUpdateAfterBind",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.UpdateAfterBindStorageImages = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.descriptorBindingStorageImageUpdateAfterBind; } },
        FeatureCase{ "descriptorBindingUpdateUnusedWhilePending",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.UpdateUnusedWhilePending = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.descriptorBindingUpdateUnusedWhilePending; } },
        FeatureCase{ "runtimeDescriptorArray",
                     [](VulkanDeviceCapabilities &c) { c.Descriptors.RuntimeDescriptorArray = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.runtimeDescriptorArray; } },
        FeatureCase{ "bufferDeviceAddress",
                     [](VulkanDeviceCapabilities &c) { c.Features.BufferDeviceAddress = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.bufferDeviceAddress; } },
        FeatureCase{ "scalarBlockLayout",
                     [](VulkanDeviceCapabilities &c) { c.Features.ScalarBlockLayout = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.scalarBlockLayout; } },
#if VE_PROFILING
        FeatureCase{ "hostQueryReset",
                     [](VulkanDeviceCapabilities &c) { c.Features.HostQueryReset = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.hostQueryReset; } },
#endif
        FeatureCase{ "timelineSemaphore",
                     [](VulkanDeviceCapabilities &c) { c.Features.TimelineSemaphore = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan12.timelineSemaphore; } },
        FeatureCase{ "synchronization2",
                     [](VulkanDeviceCapabilities &c) { c.Features.Synchronization2 = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan13.synchronization2; } },
        FeatureCase{ "dynamicRendering",
                     [](VulkanDeviceCapabilities &c) { c.Features.DynamicRendering = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan13.dynamicRendering; } },
        FeatureCase{ "maintenance4",
                     [](VulkanDeviceCapabilities &c) { c.Features.Maintenance4 = false; },
                     [](const DeviceFeatureChain &c) { return c.Vulkan13.maintenance4; } },
    };

    [[nodiscard]] VulkanDeviceCapabilities SuitableDevice(std::string_view name = "Test GPU", DeviceType type = DeviceType::DiscreteGPU) {
        VulkanDeviceCapabilities caps{};
        std::ranges::copy(name, caps.Identity.DeviceName);
        caps.Identity.DeviceType = type;
        caps.EffectiveApiVersion = VK_API_VERSION_1_3;
        caps.Queues = Queues({ Family(0, kGraphics, true) });

        VkExtensionProperties swapchain{};
        std::ranges::copy(std::string_view{ VK_KHR_SWAPCHAIN_EXTENSION_NAME }, swapchain.extensionName);
        caps.Extensions.push_back(swapchain);

        caps.Features.SamplerAnisotropy = true;
        caps.Features.ImageCubeArray = true;
        caps.Features.ShaderInt64 = true;
        caps.Features.ShaderDrawParameters = true;
        caps.Features.BufferDeviceAddress = true;
        caps.Features.ScalarBlockLayout = true;
        caps.Features.HostQueryReset = true;
        caps.Features.TimelineSemaphore = true;
        caps.Features.Synchronization2 = true;
        caps.Features.DynamicRendering = true;
        caps.Features.Maintenance4 = true;
        caps.Descriptors.DescriptorIndexing = true;
        caps.Descriptors.RuntimeDescriptorArray = true;
        caps.Descriptors.PartiallyBound = true;
        caps.Descriptors.UpdateUnusedWhilePending = true;
        caps.Descriptors.UpdateAfterBindSampledImages = true;
        caps.Descriptors.UpdateAfterBindStorageImages = true;
        caps.Descriptors.SampledImageDynamicIndexing = true;
        caps.Descriptors.StorageImageDynamicIndexing = true;
        caps.Descriptors.SampledImageNonUniformIndexing = true;
        caps.Descriptors.MaxBindlessTextures = DeviceRequirements{}.MinimumBindlessTextures;
        return caps;
    }

    [[nodiscard]] Strings Missing(const VulkanDeviceCapabilities &caps, const DeviceRequirements &requirements = {}) {
        const auto missing = MissingRequirements(caps, requirements);
        return { missing.begin(), missing.end() };
    }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// QueryDevice
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("QueryDevice - Bindless needs only the features that the descriptor heap uses", "[vulkan][deviceselection]") {
    constexpr std::array kHeapFeatures{
        &VkPhysicalDeviceVulkan12Features::descriptorIndexing,
        &VkPhysicalDeviceVulkan12Features::runtimeDescriptorArray,
        &VkPhysicalDeviceVulkan12Features::descriptorBindingPartiallyBound,
        &VkPhysicalDeviceVulkan12Features::descriptorBindingUpdateUnusedWhilePending,
        &VkPhysicalDeviceVulkan12Features::descriptorBindingSampledImageUpdateAfterBind,
        &VkPhysicalDeviceVulkan12Features::descriptorBindingStorageImageUpdateAfterBind,
        &VkPhysicalDeviceVulkan12Features::shaderSampledImageArrayNonUniformIndexing,
    };

    const FunctionOverride getProperties(vkGetPhysicalDeviceProperties, &FakeDriver::GetProperties);
    const FunctionOverride getProperties2(vkGetPhysicalDeviceProperties2, &FakeDriver::GetProperties2);
    const FunctionOverride getExtensions(vkEnumerateDeviceExtensionProperties, &FakeDriver::GetExtensions);
    const FunctionOverride getFeatures2(vkGetPhysicalDeviceFeatures2, &FakeDriver::GetFeatures2);
    const FunctionOverride getMemoryProperties2(vkGetPhysicalDeviceMemoryProperties2, &FakeDriver::GetMemoryProperties2);
    const FunctionOverride getQueueFamilies2(vkGetPhysicalDeviceQueueFamilyProperties2, &FakeDriver::GetQueueFamilies2);

    FakeDriver::sVulkan12 = {};
    for (const auto feature : kHeapFeatures) FakeDriver::sVulkan12.*feature = VK_TRUE;

    const auto complete = QueryDevice(VK_NULL_HANDLE, VK_NULL_HANDLE);
    REQUIRE(complete.has_value());
    CHECK(complete->Features.Bindless);

    for (usize i = 0; i < kHeapFeatures.size(); ++i) {
        CAPTURE(i);

        FakeDriver::sVulkan12.*kHeapFeatures[i] = VK_FALSE;
        const auto incomplete = QueryDevice(VK_NULL_HANDLE, VK_NULL_HANDLE);
        FakeDriver::sVulkan12.*kHeapFeatures[i] = VK_TRUE;

        REQUIRE(incomplete.has_value());
        CHECK_FALSE(incomplete->Features.Bindless);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// MissingRequirements
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("MissingRequirements - a device with everything lacks nothing", "[vulkan][deviceselection]") {
    REQUIRE(Missing(SuitableDevice()).empty());
}

TEST_CASE("MissingRequirements - names each missing feature", "[vulkan][deviceselection]") {
    for (const FeatureCase &feature : kFeatureCases) {
        CAPTURE(feature.Name);

        VulkanDeviceCapabilities caps = SuitableDevice();
        feature.Remove(caps);

        CHECK(Missing(caps) == Strings{ std::string(feature.Name) });
    }
}

TEST_CASE("MissingRequirements - lists every missing feature, not only the first", "[vulkan][deviceselection]") {
    VulkanDeviceCapabilities caps = SuitableDevice();
    caps.Features.TimelineSemaphore = false;
    caps.Features.Maintenance4 = false;

    REQUIRE(Missing(caps) == Strings{ "timelineSemaphore", "maintenance4" });
}

TEST_CASE("MissingRequirements - an old device is rejected on its version alone", "[vulkan][deviceselection]") {
    VulkanDeviceCapabilities identityOnly{};
    identityOnly.EffectiveApiVersion = VK_API_VERSION_1_2;
    REQUIRE(Missing(identityOnly) == Strings{ "Vulkan 1.3" });

    VulkanDeviceCapabilities newer = SuitableDevice();
    newer.EffectiveApiVersion = VK_API_VERSION_1_4;
    REQUIRE(Missing(newer).empty());
}

TEST_CASE("MissingRequirements - presenting needs the swapchain extension", "[vulkan][deviceselection]") {
    VulkanDeviceCapabilities caps = SuitableDevice();
    caps.Extensions.clear();

    REQUIRE(Missing(caps) == Strings{ VK_KHR_SWAPCHAIN_EXTENSION_NAME });
    REQUIRE(Missing(caps, { .RequirePresent = false }).empty());
}

TEST_CASE("MissingRequirements - graphics and present must share a queue family", "[vulkan][deviceselection]") {
    VulkanDeviceCapabilities caps = SuitableDevice();

    SECTION("present only on another family") {
        caps.Queues = Queues({ Family(0, kGraphics, false), Family(1, kCompute, true) });
        REQUIRE(Missing(caps) == Strings{ "queue family with both graphics and present" });
    }

    SECTION("no family presents") {
        caps.Queues = Queues({ Family(0, kGraphics, false) });
        REQUIRE(Missing(caps) == Strings{ "queue family with both graphics and present" });
    }

    SECTION("no family draws") {
        caps.Queues = Queues({ Family(0, kCompute, true) });
        REQUIRE(Missing(caps) == Strings{ "graphics queue family" });
    }
}

TEST_CASE("MissingRequirements - a renderer without a window doesn't need present", "[vulkan][deviceselection]") {
    VulkanDeviceCapabilities caps = SuitableDevice();
    caps.Queues = Queues({ Family(0, kGraphics, false) });

    REQUIRE(Missing(caps, { .RequirePresent = false }).empty());

    caps.Queues = Queues({ Family(0, kCompute, false) });
    REQUIRE(Missing(caps, { .RequirePresent = false }) == Strings{ "graphics queue family" });
}

TEST_CASE("MissingRequirements - the bindless heap must hold enough textures", "[vulkan][deviceselection]") {
    REQUIRE(DeviceRequirements{}.MinimumBindlessTextures == 65'536);

    VulkanDeviceCapabilities caps = SuitableDevice();

    SECTION("exactly enough") {
        caps.Descriptors.MaxBindlessTextures = 65'536;
        REQUIRE(Missing(caps).empty());
    }

    SECTION("one too few") {
        caps.Descriptors.MaxBindlessTextures = 65'535;
        REQUIRE(Missing(caps) == Strings{ "65536 bindless textures" });
    }

    SECTION("a different minimum") {
        caps.Descriptors.MaxBindlessTextures = 1'000;
        REQUIRE(Missing(caps, { .MinimumBindlessTextures = 1'000 }).empty());
        REQUIRE(Missing(caps, { .MinimumBindlessTextures = 1'001 }) == Strings{ "1001 bindless textures" });
    }
}

TEST_CASE("DeviceRequirements - enables the swapchain extension only when presenting", "[vulkan][deviceselection]") {
    const auto extensions = DeviceRequirements{}.Extensions();

    REQUIRE(extensions.size() == 1);
    REQUIRE(std::string_view{ extensions[0] } == VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    REQUIRE(DeviceRequirements{ .RequirePresent = false }.Extensions().empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Feature table
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("RequiredDeviceFeatures - this file covers every row", "[vulkan][deviceselection]") {
    REQUIRE(std::ranges::equal(RequiredDeviceFeatures(), kFeatureCases, {}, &RequiredDeviceFeature::Name, &FeatureCase::Name));
}

TEST_CASE("RequiredDeviceFeatures - each row turns on its own feature and no other", "[vulkan][deviceselection]") {
    for (const RequiredDeviceFeature &row : RequiredDeviceFeatures()) {
        CAPTURE(row.Name);

        DeviceFeatureChain chain;
        row.Toggle(chain) = VK_TRUE;

        for (const FeatureCase &feature : kFeatureCases) {
            CAPTURE(feature.Name);
            CHECK(feature.IsOn(chain) == (feature.Name == row.Name ? VK_TRUE : VK_FALSE));
        }
    }
}

TEST_CASE("EnableRequiredFeatures - turns on every required feature", "[vulkan][deviceselection]") {
    DeviceFeatureChain chain;

    for (const FeatureCase &feature : kFeatureCases) {
        CAPTURE(feature.Name);
        CHECK(feature.IsOn(chain) == VK_FALSE);
    }

    EnableRequiredFeatures(chain);

    for (const FeatureCase &feature : kFeatureCases) {
        CAPTURE(feature.Name);
        CHECK(feature.IsOn(chain) == VK_TRUE);
    }
}

TEST_CASE("DeviceFeatureChain - links every structure once and ends", "[vulkan][deviceselection]") {
    const DeviceFeatureChain chain;
    std::vector<VkStructureType> types;

    for (auto *node = reinterpret_cast<const VkBaseInStructure *>(&chain.Core); nullptr != node; node = node->pNext) {
        types.push_back(node->sType);
        REQUIRE(types.size() <= 4);
    }

    REQUIRE(types == std::vector{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
                                  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES });
}

// ---------------------------------------------------------------------------------------------------------------------
// AssignQueueFamilies
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("AssignQueueFamilies - one family does everything", "[vulkan][deviceselection]") {
    const VulkanDeviceQueueCapabilities queues = Queues({ Family(0, kGraphics, true) });

    REQUIRE(queues.GraphicsFamily == 0);
    REQUIRE(queues.PresentFamily == 0);
    REQUIRE(queues.ComputeFamily == 0);
    REQUIRE(queues.TransferFamily == 0);
    REQUIRE_FALSE(queues.HasDedicatedComputeQueue);
    REQUIRE_FALSE(queues.HasDedicatedTransferQueue);
    REQUIRE_FALSE(queues.SupportsAsyncCompute);
    REQUIRE_FALSE(queues.SupportsAsyncTransfer);
}

TEST_CASE("AssignQueueFamilies - prefers dedicated compute and transfer families", "[vulkan][deviceselection]") {
    const VulkanDeviceQueueCapabilities queues = Queues({ Family(0, kGraphics, true), Family(1, kCompute, true), Family(2, kTransfer, false) });

    REQUIRE(queues.GraphicsFamily == 0);
    REQUIRE(queues.PresentFamily == 0);
    REQUIRE(queues.ComputeFamily == 1);
    REQUIRE(queues.TransferFamily == 2);
    REQUIRE(queues.SupportsAsyncCompute);
    REQUIRE(queues.SupportsAsyncTransfer);
}

TEST_CASE("AssignQueueFamilies - picks the graphics family that can present, even when it isn't first", "[vulkan][deviceselection]") {
    const VulkanDeviceQueueCapabilities queues = Queues({ Family(0, kGraphics, false), Family(1, kCompute, true), Family(2, kGraphics, true) });

    REQUIRE(queues.GraphicsFamily == 2);
    REQUIRE(queues.PresentFamily == 2);
}

TEST_CASE("AssignQueueFamilies - keeps separate families when none does both", "[vulkan][deviceselection]") {
    const VulkanDeviceQueueCapabilities queues = Queues({ Family(0, kGraphics, false), Family(1, kCompute, true) });

    REQUIRE(queues.GraphicsFamily == 0);
    REQUIRE(queues.PresentFamily == 1);
}

TEST_CASE("AssignQueueFamilies - leaves unsupported roles invalid", "[vulkan][deviceselection]") {
    const VulkanDeviceQueueCapabilities none = Queues({});
    REQUIRE(none.GraphicsFamily == kInvalidQueueFamilyIndex);
    REQUIRE(none.PresentFamily == kInvalidQueueFamilyIndex);
    REQUIRE(none.ComputeFamily == kInvalidQueueFamilyIndex);
    REQUIRE(none.TransferFamily == kInvalidQueueFamilyIndex);

    const VulkanDeviceQueueCapabilities transferOnly = Queues({ Family(0, kTransfer, false) });
    REQUIRE(transferOnly.GraphicsFamily == kInvalidQueueFamilyIndex);
    REQUIRE(transferOnly.TransferFamily == 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// ScoreDevice
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ScoreDevice - device class outranks every bonus", "[vulkan][deviceselection]") {
    const std::array types{ DeviceType::Other, DeviceType::CPU, DeviceType::VirtualGPU };

    for (usize i = 1; i < types.size(); ++i) {
        CHECK(ScoreDevice(SuitableDevice("a", types[i])) > ScoreDevice(SuitableDevice("b", types[i - 1])));
    }

    VulkanDeviceCapabilities integrated = SuitableDevice("integrated", DeviceType::IntegratedGPU);
    CHECK(ScoreDevice(integrated) > ScoreDevice(SuitableDevice("virtual", DeviceType::VirtualGPU)));

    integrated.Features.Bindless = true;
    integrated.Features.MeshShader = true;
    integrated.Features.RayTracingPipeline = true;
    integrated.Queues.SupportsAsyncCompute = true;
    integrated.Queues.SupportsAsyncTransfer = true;
    integrated.Memory.DeviceLocalBytes = u64{ 128 } << 30;

    CHECK(ScoreDevice(SuitableDevice("discrete", DeviceType::DiscreteGPU)) > ScoreDevice(integrated));
}

TEST_CASE("ScoreDevice - each bonus raises the score, and any bonus outranks memory", "[vulkan][deviceselection]") {
    using Change = void (*)(VulkanDeviceCapabilities &);
    const Change bonus = GENERATE(Change{ [](VulkanDeviceCapabilities &c) { c.Features.Bindless = true; } },
                                  Change{ [](VulkanDeviceCapabilities &c) { c.Features.MeshShader = true; } },
                                  Change{ [](VulkanDeviceCapabilities &c) { c.Features.RayTracingPipeline = true; } },
                                  Change{ [](VulkanDeviceCapabilities &c) { c.Queues.SupportsAsyncCompute = true; } },
                                  Change{ [](VulkanDeviceCapabilities &c) { c.Queues.SupportsAsyncTransfer = true; } });

    VulkanDeviceCapabilities improved = SuitableDevice();
    bonus(improved);

    VulkanDeviceCapabilities moreMemory = SuitableDevice();
    moreMemory.Memory.DeviceLocalBytes = u64{ 128 } << 30;

    REQUIRE(ScoreDevice(moreMemory) > ScoreDevice(SuitableDevice()));
    REQUIRE(ScoreDevice(improved) > ScoreDevice(moreMemory));
}

// ---------------------------------------------------------------------------------------------------------------------
// ChooseDevice
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ChooseDevice - picks the highest scoring device wherever it is in the list", "[vulkan][deviceselection]") {
    std::vector<VulkanDeviceCapabilities> devices;
    devices.push_back(SuitableDevice("cpu", DeviceType::CPU));
    devices.push_back(SuitableDevice("discrete", DeviceType::DiscreteGPU));
    devices.push_back(SuitableDevice("integrated", DeviceType::IntegratedGPU));

    REQUIRE(ChooseDevice(devices, {}, "") == 1);
}

TEST_CASE("ChooseDevice - never picks an unsuitable device", "[vulkan][deviceselection]") {
    std::vector<VulkanDeviceCapabilities> devices;
    devices.push_back(SuitableDevice("discrete", DeviceType::DiscreteGPU));
    devices[0].Features.TimelineSemaphore = false;

    REQUIRE(ChooseDevice(devices, {}, "") == std::nullopt);

    devices.push_back(SuitableDevice("cpu", DeviceType::CPU));
    REQUIRE(ChooseDevice(devices, {}, "") == 1);
}

TEST_CASE("ChooseDevice - a suitable device that scores zero is still picked", "[vulkan][deviceselection]") {
    const std::array devices{ SuitableDevice("other", DeviceType::Other) };

    REQUIRE(ScoreDevice(devices[0]) == 0);
    REQUIRE(ChooseDevice(devices, {}, "") == 0);
}

TEST_CASE("ChooseDevice - the first of two equal devices wins", "[vulkan][deviceselection]") {
    const std::array devices{ SuitableDevice("first"), SuitableDevice("second") };

    REQUIRE(ChooseDevice(devices, {}, "") == 0);
}

TEST_CASE("ChooseDevice - no devices gives nothing", "[vulkan][deviceselection]") {
    REQUIRE(ChooseDevice({}, {}, "") == std::nullopt);
}

TEST_CASE("ChooseDevice - a name filter overrides the score", "[vulkan][deviceselection]") {
    std::vector<VulkanDeviceCapabilities> devices;
    devices.push_back(SuitableDevice("AMD Radeon RX 6900 XT (RADV NAVI21)", DeviceType::DiscreteGPU));
    devices.push_back(SuitableDevice("llvmpipe (LLVM 21, 256 bits)", DeviceType::CPU));

    CHECK(ChooseDevice(devices, {}, "llvmpipe") == 1);
    CHECK(ChooseDevice(devices, {}, "LLVMPipe") == 1);
    CHECK(ChooseDevice(devices, {}, "6900") == 0);
    CHECK(ChooseDevice(devices, {}, "geforce") == std::nullopt);
}

TEST_CASE("ChooseDevice - a name filter doesn't excuse missing requirements", "[vulkan][deviceselection]") {
    std::vector<VulkanDeviceCapabilities> devices;
    devices.push_back(SuitableDevice("discrete", DeviceType::DiscreteGPU));
    devices.push_back(SuitableDevice("llvmpipe", DeviceType::CPU));
    devices[1].Features.DynamicRendering = false;

    REQUIRE(ChooseDevice(devices, {}, "llvmpipe") == std::nullopt);
}

TEST_CASE("HasLabelReader - needs a tool that says it reads labels", "[vulkan][deviceselection][labels]") {
    struct Case final {
        std::vector<VkToolPurposeFlags> Purposes;
        VkResult CountResult;
        VkResult FillResult;
        bool HasReader;
    };

    constexpr VkToolPurposeFlags kLabels = VK_TOOL_PURPOSE_DEBUG_MARKERS_BIT_EXT;
    constexpr VkToolPurposeFlags kOthers = VK_TOOL_PURPOSE_VALIDATION_BIT | VK_TOOL_PURPOSE_PROFILING_BIT | VK_TOOL_PURPOSE_TRACING_BIT;

    const Case expected = GENERATE_COPY(Case{ {}, VK_SUCCESS, VK_SUCCESS, false },
                                        Case{ { kOthers }, VK_SUCCESS, VK_SUCCESS, false },
                                        Case{ { kLabels }, VK_SUCCESS, VK_SUCCESS, true },
                                        Case{ { kOthers, 0, kOthers | kLabels }, VK_SUCCESS, VK_SUCCESS, true },
                                        // If the driver returns an error, nobody knows which tools are attached, so the
                                        // labels must stay.
                                        Case{ {}, VK_ERROR_OUT_OF_HOST_MEMORY, VK_SUCCESS, true },
                                        Case{ { kOthers }, VK_SUCCESS, VK_ERROR_OUT_OF_HOST_MEMORY, true },
                                        Case{ { kOthers }, VK_SUCCESS, VK_INCOMPLETE, true });
    CAPTURE(expected.Purposes, expected.CountResult, expected.FillResult);

    FakeTools::sPurposes = expected.Purposes;
    FakeTools::sCountResult = expected.CountResult;
    FakeTools::sFillResult = expected.FillResult;
    const FunctionOverride getTools(vkGetPhysicalDeviceToolProperties, &FakeTools::Get);

    REQUIRE(HasLabelReader(VK_NULL_HANDLE) == expected.HasReader);
}
