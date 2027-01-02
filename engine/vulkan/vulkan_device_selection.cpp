module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;

namespace Vulkyrie {

    namespace {

        [[nodiscard]] VE_INLINE constexpr DeviceType toDeviceType(VkPhysicalDeviceType deviceType) {
            switch (deviceType) {
                case VK_PHYSICAL_DEVICE_TYPE_OTHER:
                    return DeviceType::Other;
                case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                    return DeviceType::IntegratedGPU;
                case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                    return DeviceType::DiscreteGPU;
                case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                    return DeviceType::VirtualGPU;
                case VK_PHYSICAL_DEVICE_TYPE_CPU:
                    return DeviceType::CPU;
                default:
                    return DeviceType::Other;
            }
        }

        [[nodiscard]] VE_INLINE constexpr VendorID toVendorID(u32 vendorID) noexcept {
            switch (vendorID) {
                case 0x1002:
                    return VendorID::AMD;
                case 0x10DE:
                    return VendorID::NVIDIA;
                case 0x8086:
                    return VendorID::Intel;
                case 0x106B:
                    return VendorID::Apple;
                case 0x13B5:
                    return VendorID::ARM;
                case 0x5143:
                    return VendorID::Qualcomm;
                case 0x1010:
                    return VendorID::ImaginationTechnologies;
                case 0x14E4:
                    return VendorID::Broadcom;
                default:
                    return VendorID::Unknown;
            }
        }

        StatusCode getSupportedDeviceExtensions(VkPhysicalDevice device, RendererVector<VkExtensionProperties> &extensions) {
            u32 extensionCount = 0;
            VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr),
                                           StatusCode::FailedToQueryVulkanDeviceExtensions);

            extensions.resize(extensionCount);

            VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, extensions.data()),
                                           StatusCode::FailedToQueryVulkanDeviceExtensions);

            return StatusCode::Successful;
        }

        // The console sink formats each message in a stack buffer of 2 KB. Log one line at a time, because a single
        // message with everything would be cut off.
        [[maybe_unused]] void logCapabilities(const VulkanDeviceCapabilities &caps) {
            const std::string text = caps.ToString();

            for ([[maybe_unused]] const auto line : std::views::split(text, '\n')) {
                VINFO("{}", std::string_view(line.begin(), line.end()));
            }
        }

        [[nodiscard]] VE_INLINE bool containsIgnoringCase(std::string_view text, std::string_view part) {
            const auto toLower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };

            return !std::ranges::search(text, part, {}, toLower, toLower).empty() || part.empty();
        }

        // Every feature in this table is required, so devices without it are rejected, and it is also turned on. The
        // names are those of the Vulkan members.
        constexpr std::array kRequiredDeviceFeatures{
            RequiredDeviceFeature{ "samplerAnisotropy",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.SamplerAnisotropy; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.samplerAnisotropy; } },
            RequiredDeviceFeature{ "imageCubeArray",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.ImageCubeArray; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.imageCubeArray; } },
            // Arrays of descriptors need these even if every invocation uses the same index, unless it is a constant.
            RequiredDeviceFeature{ "shaderSampledImageArrayDynamicIndexing",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.SampledImageDynamicIndexing; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.shaderSampledImageArrayDynamicIndexing; } },
            RequiredDeviceFeature{ "shaderStorageImageArrayDynamicIndexing",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.StorageImageDynamicIndexing; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.shaderStorageImageArrayDynamicIndexing; } },
            // GpuPtr converts its two 32-bit halves to a 64-bit address.
            RequiredDeviceFeature{ "shaderInt64",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.ShaderInt64; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Core.features.shaderInt64; } },
            // For SV_VertexID and SV_InstanceID, Slang generates SPIR-V that needs the DrawParameters capability.
            RequiredDeviceFeature{ "shaderDrawParameters",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.ShaderDrawParameters; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan11.shaderDrawParameters; } },
            RequiredDeviceFeature{ "descriptorIndexing",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.DescriptorIndexing; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.descriptorIndexing; } },
            RequiredDeviceFeature{ "shaderSampledImageArrayNonUniformIndexing",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.SampledImageNonUniformIndexing; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.shaderSampledImageArrayNonUniformIndexing; } },
            RequiredDeviceFeature{ "descriptorBindingPartiallyBound",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.PartiallyBound; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.descriptorBindingPartiallyBound; } },
            // This one covers samplers too. They have no feature of their own.
            RequiredDeviceFeature{ "descriptorBindingSampledImageUpdateAfterBind",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.UpdateAfterBindSampledImages; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.descriptorBindingSampledImageUpdateAfterBind; } },
            RequiredDeviceFeature{ "descriptorBindingStorageImageUpdateAfterBind",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.UpdateAfterBindStorageImages; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.descriptorBindingStorageImageUpdateAfterBind; } },
            RequiredDeviceFeature{ "descriptorBindingUpdateUnusedWhilePending",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.UpdateUnusedWhilePending; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.descriptorBindingUpdateUnusedWhilePending; } },
            RequiredDeviceFeature{ "runtimeDescriptorArray",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Descriptors.RuntimeDescriptorArray; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.runtimeDescriptorArray; } },
            RequiredDeviceFeature{ "bufferDeviceAddress",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.BufferDeviceAddress; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.bufferDeviceAddress; } },
            // The shaders are compiled with -fvk-use-scalar-layout, which gives their structs the layout of C++.
            RequiredDeviceFeature{ "scalarBlockLayout",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.ScalarBlockLayout; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.scalarBlockLayout; } },
#if VE_PROFILING
            RequiredDeviceFeature{ "hostQueryReset",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.HostQueryReset; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.hostQueryReset; } },
#endif
            RequiredDeviceFeature{ "timelineSemaphore",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.TimelineSemaphore; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan12.timelineSemaphore; } },
            RequiredDeviceFeature{ "synchronization2",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.Synchronization2; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan13.synchronization2; } },
            RequiredDeviceFeature{ "dynamicRendering",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.DynamicRendering; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan13.dynamicRendering; } },
            RequiredDeviceFeature{ "maintenance4",
                                   [](const VulkanDeviceCapabilities &caps) { return caps.Features.Maintenance4; },
                                   [](DeviceFeatureChain &chain) -> VkBool32 & { return chain.Vulkan13.maintenance4; } },
        };

    } // namespace

    DeviceFeatureChain::DeviceFeatureChain() {
        Core.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        Core.pNext = &Vulkan11;
        Vulkan11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        Vulkan11.pNext = &Vulkan12;
        Vulkan12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        Vulkan12.pNext = &Vulkan13;
        Vulkan13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    }

    std::span<const RequiredDeviceFeature> RequiredDeviceFeatures() {
        return kRequiredDeviceFeatures;
    }

    void EnableRequiredFeatures(DeviceFeatureChain &chain) {
        for (const RequiredDeviceFeature &feature : kRequiredDeviceFeatures) {
            feature.Toggle(chain) = VK_TRUE;
        }
    }

    void AssignQueueFamilies(VulkanDeviceQueueCapabilities &queues) {
        const auto firstFamily = [&queues](auto &&accepts) {
            const auto family = std::ranges::find_if(queues.Families, accepts);

            return queues.Families.end() == family ? kInvalidQueueFamilyIndex : family->FamilyIndex;
        };

        const auto preferred = [](u32 family, u32 fallback) { return kInvalidQueueFamilyIndex == family ? fallback : family; };

        using Family = VulkanQueueFamilyCapabilities;

        const u32 graphicsAndPresent = firstFamily([](const Family &q) { return q.SupportsGraphics && q.SupportsPresent; });
        const u32 dedicatedCompute = firstFamily([](const Family &q) { return q.SupportsCompute && !q.SupportsGraphics; });
        const u32 dedicatedTransfer = firstFamily([](const Family &q) { return q.SupportsTransfer && !q.SupportsGraphics && !q.SupportsCompute; });

        queues.GraphicsFamily = preferred(graphicsAndPresent, firstFamily([](const Family &q) { return q.SupportsGraphics; }));
        queues.PresentFamily = preferred(graphicsAndPresent, firstFamily([](const Family &q) { return q.SupportsPresent; }));

        // Prefer families that don't support graphics. Their work can then run on a different hardware queue, at the
        // same time as graphics work.
        queues.ComputeFamily = preferred(dedicatedCompute, firstFamily([](const Family &q) { return q.SupportsCompute; }));
        queues.TransferFamily = preferred(dedicatedTransfer, firstFamily([](const Family &q) { return q.SupportsTransfer; }));

        queues.HasDedicatedComputeQueue = kInvalidQueueFamilyIndex != dedicatedCompute;
        queues.HasDedicatedTransferQueue = kInvalidQueueFamilyIndex != dedicatedTransfer;
        queues.SupportsAsyncCompute = queues.HasDedicatedComputeQueue && queues.ComputeFamily != queues.GraphicsFamily;
        queues.SupportsAsyncTransfer = queues.HasDedicatedTransferQueue && queues.TransferFamily != queues.GraphicsFamily;
    }

    std::expected<VulkanDeviceCapabilities, StatusCode> QueryDevice(VkPhysicalDevice device, VkSurfaceKHR surface) {
        VkPhysicalDeviceProperties baseProperties{};
        vkGetPhysicalDeviceProperties(device, &baseProperties);

        VulkanDeviceCapabilities caps{};

        // deviceName has 256 bytes and the destination has 255. Copying it as a C string makes sure that the result
        // ends with a null character, and leaves out the unused bytes after the name.
        std::snprintf(caps.Identity.DeviceName,
                      sizeof(caps.Identity.DeviceName),
                      "%.*s",
                      static_cast<int>(sizeof(caps.Identity.DeviceName) - 1),
                      baseProperties.deviceName);

        caps.Identity.RawVendorID = baseProperties.vendorID;
        caps.Identity.VendorID = toVendorID(baseProperties.vendorID);
        caps.Identity.DeviceID = baseProperties.deviceID;
        caps.Identity.ApiVersion = baseProperties.apiVersion;
        caps.Identity.DriverVersion = baseProperties.driverVersion;
        caps.Identity.DeviceType = toDeviceType(baseProperties.deviceType);
        std::ranges::copy(baseProperties.pipelineCacheUUID, caps.Identity.PipelineCacheUUID);

        // The instance was created with Vulkan 1.4, so nothing newer can be used, even if the device reports a higher
        // version. All version checks below use this value and not apiVersion.
        caps.EffectiveApiVersion = std::min(kVulkanApiVersion, baseProperties.apiVersion);

        if (const StatusCode status = getSupportedDeviceExtensions(device, caps.Extensions); StatusCode::Successful != status) {
            return std::unexpected(status);
        }

        const auto hasExtension = [&caps](const char *name) { return caps.HasExtension(name); };

        // Before Vulkan 1.3, the structures that are chained below must not be passed to the driver.
        // MissingRequirements rejects such a device because of its version alone, so only its identity is needed.
        if (VK_API_VERSION_1_3 > caps.EffectiveApiVersion) {
            return caps;
        }

        const bool supportsVulkan14 = kVulkanApiVersion <= caps.EffectiveApiVersion;

        // ----------------------------------------------------------------------------------------------------
        // Query physical device properties.
        // ----------------------------------------------------------------------------------------------------
        VkPhysicalDeviceVulkan11Properties p11{};
        p11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;

        VkPhysicalDeviceVulkan12Properties p12{};
        p12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;

        VkPhysicalDeviceVulkan13Properties p13{};
        p13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES;

        VkPhysicalDeviceVulkan14Properties p14{};
        p14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES;

        VkPhysicalDeviceMeshShaderPropertiesEXT meshProperties{};
        meshProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT;

        VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingProperties{};
        rayTracingProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;

        VkPhysicalDeviceProperties2 deviceProperties{};
        deviceProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;

        void **propertyNext = &deviceProperties.pNext;

        const auto chainProperty = [&propertyNext](auto &structure) {
            *propertyNext = &structure;
            propertyNext = &structure.pNext;
        };

        chainProperty(p11);
        chainProperty(p12);
        chainProperty(p13);

        if (supportsVulkan14) {
            chainProperty(p14);
        }

        const bool hasMeshExtension = hasExtension(VK_EXT_MESH_SHADER_EXTENSION_NAME);
        const bool hasRayTracingPipelineExtension = hasExtension(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);

        if (hasMeshExtension) {
            chainProperty(meshProperties);
        }

        if (hasRayTracingPipelineExtension) {
            chainProperty(rayTracingProperties);
        }

        vkGetPhysicalDeviceProperties2(device, &deviceProperties);

        const VkPhysicalDeviceProperties &p = deviceProperties.properties;
        const VkPhysicalDeviceLimits &l = p.limits;

        caps.Identity.DriverID = p12.driverID;
        std::snprintf(caps.Identity.DriverInfo, sizeof(caps.Identity.DriverInfo), "%s %s", p12.driverName, p12.driverInfo);

        caps.Limits.MaxTexture1DDim = l.maxImageDimension1D;
        caps.Limits.MaxTexture2DDim = l.maxImageDimension2D;
        caps.Limits.MaxTexture3DDim = l.maxImageDimension3D;
        caps.Limits.MaxTextureCubeDim = l.maxImageDimensionCube;
        caps.Limits.MaxTextureArrayLayers = l.maxImageArrayLayers;

        caps.Limits.MaxColorAttachments = l.maxColorAttachments;
        caps.Limits.MaxViewports = l.maxViewports;
        caps.Limits.MaxViewportDimensions[0] = l.maxViewportDimensions[0];
        caps.Limits.MaxViewportDimensions[1] = l.maxViewportDimensions[1];
        caps.Limits.MaxFramebufferWidth = l.maxFramebufferWidth;
        caps.Limits.MaxFramebufferHeight = l.maxFramebufferHeight;
        caps.Limits.MaxFramebufferLayers = l.maxFramebufferLayers;

        caps.Limits.MaxPushConstantBytes = l.maxPushConstantsSize;

        for (u32 i = 0; i < 3; ++i) {
            caps.Limits.MaxComputeWorkgroupSize[i] = l.maxComputeWorkGroupSize[i];
            caps.Limits.MaxComputeWorkgroupCount[i] = l.maxComputeWorkGroupCount[i];
        }

        caps.Limits.MaxComputeWorkgroupInvocations = l.maxComputeWorkGroupInvocations;

        caps.Limits.MinUniformBufferAlign = l.minUniformBufferOffsetAlignment;
        caps.Limits.MinStorageBufferAlign = l.minStorageBufferOffsetAlignment;
        caps.Limits.MinTexelBufferOffsetAlign = l.minTexelBufferOffsetAlignment;
        caps.Limits.OptimalBufferCopyAlign = l.optimalBufferCopyOffsetAlignment;
        caps.Limits.OptimalBufferCopyRowPitchAlign = l.optimalBufferCopyRowPitchAlignment;
        caps.Limits.MinMemoryMapAlign = l.minMemoryMapAlignment;
        caps.Limits.NonCoherentAtomSize = l.nonCoherentAtomSize;
        caps.Limits.BufferImageGranularity = l.bufferImageGranularity;
        caps.Limits.MaxSamplerAnisotropy = l.maxSamplerAnisotropy;
        caps.Limits.MaxSamplerAllocationCount = l.maxSamplerAllocationCount;

        caps.Limits.MaxUniformBufferRange = l.maxUniformBufferRange;
        caps.Limits.MaxStorageBufferRange = l.maxStorageBufferRange;
        caps.Limits.MaxTexelBufferElements = l.maxTexelBufferElements;
        caps.Limits.MaxMemoryAllocationSize = p11.maxMemoryAllocationSize;

        caps.Limits.MaxVertexInputAttributes = l.maxVertexInputAttributes;
        caps.Limits.MaxVertexInputBindings = l.maxVertexInputBindings;
        caps.Limits.MaxVertexInputAttributeOffset = l.maxVertexInputAttributeOffset;
        caps.Limits.MaxVertexInputBindingStride = l.maxVertexInputBindingStride;

        caps.Limits.FramebufferColorSampleCounts = l.framebufferColorSampleCounts;
        caps.Limits.FramebufferDepthSampleCounts = l.framebufferDepthSampleCounts;

        caps.Limits.TimestampPeriodNs = l.timestampPeriod;
        caps.Limits.TimestampComputeAndGraphics = l.timestampComputeAndGraphics;

        caps.Subgroups.Size = p11.subgroupSize;
        caps.Subgroups.SupportedStages = p11.subgroupSupportedStages;
        caps.Subgroups.SupportedOperations = p11.subgroupSupportedOperations;
        caps.Subgroups.MinSize = p13.minSubgroupSize;
        caps.Subgroups.MaxSize = p13.maxSubgroupSize;

        caps.Descriptors.MaxUpdateAfterBindDescriptors = p12.maxUpdateAfterBindDescriptorsInAllPools;
        caps.Descriptors.MaxUpdateAfterBindSampledImages = p12.maxDescriptorSetUpdateAfterBindSampledImages;
        caps.Descriptors.MaxUpdateAfterBindStorageImages = p12.maxDescriptorSetUpdateAfterBindStorageImages;
        caps.Descriptors.MaxUpdateAfterBindUniformBuffers = p12.maxDescriptorSetUpdateAfterBindUniformBuffers;
        caps.Descriptors.MaxUpdateAfterBindStorageBuffers = p12.maxDescriptorSetUpdateAfterBindStorageBuffers;
        caps.Descriptors.MaxUpdateAfterBindSamplers = p12.maxDescriptorSetUpdateAfterBindSamplers;

        caps.Descriptors.MaxPerStageUpdateAfterBindSamplers = p12.maxPerStageDescriptorUpdateAfterBindSamplers;
        caps.Descriptors.MaxPerStageUpdateAfterBindSampledImages = p12.maxPerStageDescriptorUpdateAfterBindSampledImages;
        caps.Descriptors.MaxPerStageUpdateAfterBindStorageImages = p12.maxPerStageDescriptorUpdateAfterBindStorageImages;
        caps.Descriptors.MaxPerStageUpdateAfterBindUniformBuffers = p12.maxPerStageDescriptorUpdateAfterBindUniformBuffers;
        caps.Descriptors.MaxPerStageUpdateAfterBindStorageBuffers = p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers;
        caps.Descriptors.MaxPerStageUpdateAfterBindResources = p12.maxPerStageUpdateAfterBindResources;

        caps.Descriptors.MaxBindlessTextures =
            std::min(caps.Descriptors.MaxUpdateAfterBindSampledImages, caps.Descriptors.MaxPerStageUpdateAfterBindSampledImages);

        caps.Descriptors.MaxBindlessStorageImages =
            std::min(caps.Descriptors.MaxUpdateAfterBindStorageImages, caps.Descriptors.MaxPerStageUpdateAfterBindStorageImages);

        caps.Descriptors.MaxBindlessBuffers =
            std::min(caps.Descriptors.MaxUpdateAfterBindStorageBuffers, caps.Descriptors.MaxPerStageUpdateAfterBindStorageBuffers);

        caps.Descriptors.MaxBindlessSamplers = std::min(caps.Descriptors.MaxUpdateAfterBindSamplers, caps.Descriptors.MaxPerStageUpdateAfterBindSamplers);

        if (hasMeshExtension) {
            auto &m = caps.MeshShaders;

            m.MaxMeshWorkgroupInvocations = meshProperties.maxMeshWorkGroupInvocations;
            m.MaxMeshOutputVertices = meshProperties.maxMeshOutputVertices;
            m.MaxMeshOutputPrimitives = meshProperties.maxMeshOutputPrimitives;
            m.MaxMeshSharedMemorySize = meshProperties.maxMeshSharedMemorySize;

            m.MaxTaskWorkgroupInvocations = meshProperties.maxTaskWorkGroupInvocations;
            m.MaxTaskPayloadSize = meshProperties.maxTaskPayloadSize;

            for (u32 i = 0; i < 3; ++i) {
                m.MaxMeshWorkgroupSize[i] = meshProperties.maxMeshWorkGroupSize[i];
                m.MaxMeshWorkgroupCount[i] = meshProperties.maxMeshWorkGroupCount[i];
                m.MaxTaskWorkgroupSize[i] = meshProperties.maxTaskWorkGroupSize[i];
                m.MaxTaskWorkgroupCount[i] = meshProperties.maxTaskWorkGroupCount[i];
            }

            m.MaxPreferredMeshWorkgroupInvocations = meshProperties.maxPreferredMeshWorkGroupInvocations;
            m.MaxPreferredTaskWorkgroupInvocations = meshProperties.maxPreferredTaskWorkGroupInvocations;
            m.PrefersLocalInvocationVertexOutput = meshProperties.prefersLocalInvocationVertexOutput;
            m.PrefersCompactVertexOutput = meshProperties.prefersCompactVertexOutput;
        }

        if (hasRayTracingPipelineExtension) {
            auto &r = caps.RayTracing;

            r.MaxRecursionDepth = rayTracingProperties.maxRayRecursionDepth;
            r.ShaderGroupHandleSize = rayTracingProperties.shaderGroupHandleSize;
            r.ShaderGroupHandleAlignment = rayTracingProperties.shaderGroupHandleAlignment;
            r.ShaderGroupBaseAlignment = rayTracingProperties.shaderGroupBaseAlignment;

            // The limit for width * height * depth (VUID-vkCmdTraceRaysKHR-width-03641).
            r.MaxRayDispatchInvocations = rayTracingProperties.maxRayDispatchInvocationCount;

            // The separate limit for each dimension (VUID-vkCmdTraceRaysKHR-width/height/depth-03638/03639/03640). The
            // limit above doesn't include it.
            for (u32 i = 0; i < 3; ++i) {
                r.MaxRayDispatchDim[i] = static_cast<u64>(l.maxComputeWorkGroupCount[i]) * static_cast<u64>(l.maxComputeWorkGroupSize[i]);
            }
        }

        // ----------------------------------------------------------------------------------------------------
        // Query physical device features.
        // ----------------------------------------------------------------------------------------------------
        VkPhysicalDeviceMeshShaderFeaturesEXT meshFeatures{};
        meshFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;

        VkPhysicalDeviceExtendedDynamicState3FeaturesEXT dynamicStateFeatures{};
        dynamicStateFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT;

        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT pipelineLibraryFeatures{};
        pipelineLibraryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT;

        VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR swapchainMaintenanceFeatures{};
        swapchainMaintenanceFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR;

        VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures{};
        accelerationStructureFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;

        VkPhysicalDeviceRayTracingPipelineFeaturesKHR rayTracingPipelineFeatures{};
        rayTracingPipelineFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;

        VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{};
        rayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;

        VkPhysicalDeviceVulkan14Features f14{};
        f14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;

        VkPhysicalDeviceVulkan13Features f13{};
        f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

        VkPhysicalDeviceVulkan12Features f12{};
        f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

        VkPhysicalDeviceVulkan11Features f11{};
        f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;

        VkPhysicalDeviceFeatures2 deviceFeatures{};
        deviceFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

        void **featureNext = &deviceFeatures.pNext;

        const auto chainFeature = [&featureNext](auto &structure) {
            *featureNext = &structure;
            featureNext = &structure.pNext;
        };

        chainFeature(f11);
        chainFeature(f12);
        chainFeature(f13);

        if (supportsVulkan14) {
            chainFeature(f14);
        }

        const bool hasAccelerationStructureExtension = hasExtension(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        const bool hasRayQueryExtension = hasExtension(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        const bool hasExtendedDynamicState3Extension = hasExtension(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        // VK_EXT_graphics_pipeline_library builds on VK_KHR_pipeline_library, so both must be available.
        const bool hasGraphicsPipelineLibraryExtension =
            hasExtension(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME) && hasExtension(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
        // Both extensions report the same feature through the same structure.
        const bool hasSwapchainMaintenanceExtension =
            hasExtension(VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME) || hasExtension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);

        if (hasMeshExtension) {
            chainFeature(meshFeatures);
        }

        if (hasAccelerationStructureExtension) {
            chainFeature(accelerationStructureFeatures);
        }

        if (hasRayTracingPipelineExtension) {
            chainFeature(rayTracingPipelineFeatures);
        }

        if (hasRayQueryExtension) {
            chainFeature(rayQuery);
        }

        if (hasExtendedDynamicState3Extension) {
            chainFeature(dynamicStateFeatures);
        }

        if (hasGraphicsPipelineLibraryExtension) {
            chainFeature(pipelineLibraryFeatures);
        }

        if (hasSwapchainMaintenanceExtension) {
            chainFeature(swapchainMaintenanceFeatures);
        }

        vkGetPhysicalDeviceFeatures2(device, &deviceFeatures);

        const VkPhysicalDeviceFeatures &core = deviceFeatures.features;

        caps.Features.SamplerAnisotropy = core.samplerAnisotropy;
        caps.Features.ImageCubeArray = core.imageCubeArray;
        caps.Features.IndependentBlend = core.independentBlend;
        caps.Features.MultiDrawIndirect = core.multiDrawIndirect;
        caps.Features.ShaderInt16 = core.shaderInt16;
        caps.Features.ShaderInt64 = core.shaderInt64;
        caps.Features.ShaderFloat64 = core.shaderFloat64;
        caps.Features.FragmentStoresAndAtomics = core.fragmentStoresAndAtomics;
        caps.Features.ShaderStorageImageMultisample = core.shaderStorageImageMultisample;
        caps.Features.TextureCompressionBC = core.textureCompressionBC;
        caps.Features.PipelineStatisticsQuery = core.pipelineStatisticsQuery;

        caps.Features.ShaderDrawParameters = f11.shaderDrawParameters;

        caps.Features.ShaderInt8 = f12.shaderInt8;
        caps.Features.ShaderFloat16 = f12.shaderFloat16;
        caps.Features.DrawIndirectCount = f12.drawIndirectCount;
        caps.Features.HostQueryReset = f12.hostQueryReset;
        caps.Features.TimelineSemaphore = f12.timelineSemaphore;
        caps.Features.BufferDeviceAddress = f12.bufferDeviceAddress;
        caps.Features.ScalarBlockLayout = f12.scalarBlockLayout;
        caps.Features.SamplerFilterMinmax = f12.samplerFilterMinmax;
        caps.Features.StorageBuffer8BitAccess = f12.storageBuffer8BitAccess;
        caps.Features.VulkanMemoryModel = f12.vulkanMemoryModel;

        caps.Features.DynamicRendering = f13.dynamicRendering;
        caps.Features.Synchronization2 = f13.synchronization2;
        caps.Features.Maintenance4 = f13.maintenance4;
        caps.Features.ShaderDemoteToHelperInvocation = f13.shaderDemoteToHelperInvocation;
        caps.Features.SubgroupSizeControl = f13.subgroupSizeControl;
        caps.Features.ComputeFullSubgroups = f13.computeFullSubgroups;

        // Vulkan12Features::descriptorIndexing only says that the minimum of the promoted feature is supported, so each
        // feature is stored separately. Features.Bindless combines all those that the engine's descriptor heap needs.
        // Code that needs fewer should check the single ones instead.
        VulkanDeviceDescriptorCapabilities &di = caps.Descriptors;

        di.DescriptorIndexing = f12.descriptorIndexing;
        di.RuntimeDescriptorArray = f12.runtimeDescriptorArray;
        di.PartiallyBound = f12.descriptorBindingPartiallyBound;
        di.VariableDescriptorCount = f12.descriptorBindingVariableDescriptorCount;
        di.UpdateUnusedWhilePending = f12.descriptorBindingUpdateUnusedWhilePending;

        di.UpdateAfterBindSampledImages = f12.descriptorBindingSampledImageUpdateAfterBind;
        di.UpdateAfterBindStorageImages = f12.descriptorBindingStorageImageUpdateAfterBind;
        di.UpdateAfterBindStorageBuffers = f12.descriptorBindingStorageBufferUpdateAfterBind;
        di.UpdateAfterBindUniformBuffers = f12.descriptorBindingUniformBufferUpdateAfterBind;

        // This is deliberately the same value as for sampled images. VK_DESCRIPTOR_TYPE_SAMPLER has no feature of its
        // own, and the specification uses descriptorBindingSampledImageUpdateAfterBind for it.
        di.UpdateAfterBindSamplers = f12.descriptorBindingSampledImageUpdateAfterBind;

        di.SampledImageDynamicIndexing = core.shaderSampledImageArrayDynamicIndexing;
        di.StorageImageDynamicIndexing = core.shaderStorageImageArrayDynamicIndexing;

        di.SampledImageNonUniformIndexing = f12.shaderSampledImageArrayNonUniformIndexing;
        di.StorageImageNonUniformIndexing = f12.shaderStorageImageArrayNonUniformIndexing;
        di.StorageBufferNonUniformIndexing = f12.shaderStorageBufferArrayNonUniformIndexing;
        di.UniformBufferNonUniformIndexing = f12.shaderUniformBufferArrayNonUniformIndexing;

        caps.Features.Bindless = di.DescriptorIndexing && di.RuntimeDescriptorArray && di.PartiallyBound && di.UpdateUnusedWhilePending &&
                                 di.UpdateAfterBindSampledImages && di.UpdateAfterBindStorageImages && di.SampledImageNonUniformIndexing;

        caps.Features.MeshShader = hasMeshExtension && meshFeatures.meshShader;

        caps.Features.RayTracingAccelerationStructure = hasAccelerationStructureExtension && accelerationStructureFeatures.accelerationStructure;

        caps.Features.RayTracingPipeline =
            hasRayTracingPipelineExtension && rayTracingPipelineFeatures.rayTracingPipeline && caps.Features.RayTracingAccelerationStructure;

        caps.Features.RayQuery = hasRayQueryExtension && rayQuery.rayQuery && caps.Features.RayTracingAccelerationStructure;

        caps.Features.ExtendedDynamicState3 = hasExtendedDynamicState3Extension && dynamicStateFeatures.extendedDynamicState3PolygonMode;
        caps.Features.GraphicsPipelineLibrary = hasGraphicsPipelineLibraryExtension && pipelineLibraryFeatures.graphicsPipelineLibrary;
        caps.Features.SwapchainMaintenance1 = hasSwapchainMaintenanceExtension && swapchainMaintenanceFeatures.swapchainMaintenance1;

        caps.MeshShaders.Supported = caps.Features.MeshShader;
        caps.MeshShaders.TaskShader = caps.Features.MeshShader && meshFeatures.taskShader;
        caps.MeshShaders.MultiviewMeshShader = caps.Features.MeshShader && meshFeatures.multiviewMeshShader;

        caps.RayTracing.AccelerationStructure = caps.Features.RayTracingAccelerationStructure;
        caps.RayTracing.Pipeline = caps.Features.RayTracingPipeline;
        caps.RayTracing.RayQuery = caps.Features.RayQuery;

        // ----------------------------------------------------------------------------------------------------
        // Query Physical device memory properties.
        // ----------------------------------------------------------------------------------------------------
        VkPhysicalDeviceMemoryBudgetPropertiesEXT memoryBudget{};
        memoryBudget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;

        VkPhysicalDeviceMemoryProperties2 memoryProperties{};
        memoryProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;

        caps.Memory.HasMemoryBudget = hasExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

        if (caps.Memory.HasMemoryBudget) {
            memoryProperties.pNext = &memoryBudget;
        }

        vkGetPhysicalDeviceMemoryProperties2(device, &memoryProperties);

        const VkPhysicalDeviceMemoryProperties &mem = memoryProperties.memoryProperties;

        caps.Memory.Heaps.resize(mem.memoryHeapCount);

        for (u32 i = 0; i < mem.memoryHeapCount; ++i) {
            auto &dst = caps.Memory.Heaps[i];

            dst.Size = mem.memoryHeaps[i].size;
            dst.Flags = mem.memoryHeaps[i].flags;

            if (caps.Memory.HasMemoryBudget) {
                dst.Budget = memoryBudget.heapBudget[i];
                dst.Usage = memoryBudget.heapUsage[i];
            }

            if ((dst.Flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                caps.Memory.DeviceLocalBytes += dst.Size;
                caps.Memory.DeviceLocalBudgetBytes += caps.Memory.HasMemoryBudget ? dst.Budget : dst.Size;
            }
        }

        caps.Memory.Types.resize(mem.memoryTypeCount);

        // Several memory types can share one heap, so count each heap only once. Adding up the types would report 3 to
        // 4 times the real size on most drivers.
        u32 hostVisibleHeapMask = 0;

        for (u32 i = 0; i < mem.memoryTypeCount; ++i) {
            const auto &type = mem.memoryTypes[i];

            caps.Memory.Types[i].HeapIndex = type.heapIndex;
            caps.Memory.Types[i].Properties = type.propertyFlags;

            if ((type.propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) hostVisibleHeapMask |= (1u << type.heapIndex);
        }

        for (u32 i = 0; i < mem.memoryHeapCount; ++i) {
            if ((hostVisibleHeapMask & (1u << i)) != 0) caps.Memory.HostVisibleBytes += mem.memoryHeaps[i].size;
        }

        // ----------------------------------------------------------------------------------------------------
        // Query Physical device queue family properties.
        // ----------------------------------------------------------------------------------------------------
        u32 queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties2(device, &queueFamilyCount, nullptr);

        RendererVector<VkQueueFamilyProperties2> queueProperties(queueFamilyCount);

        for (auto &property : queueProperties) {
            property.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2;
            property.pNext = nullptr;
        }

        vkGetPhysicalDeviceQueueFamilyProperties2(device, &queueFamilyCount, queueProperties.data());

        caps.Queues.Families.resize(queueFamilyCount);

        for (u32 i = 0; i < queueFamilyCount; ++i) {
            const VkQueueFlags flags = queueProperties[i].queueFamilyProperties.queueFlags;
            auto &dst = caps.Queues.Families[i];

            dst.FamilyIndex = i;
            dst.Flags = flags;
            dst.QueueCount = queueProperties[i].queueFamilyProperties.queueCount;
            dst.TimestampValidBits = queueProperties[i].queueFamilyProperties.timestampValidBits;

            dst.SupportsGraphics = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
            dst.SupportsCompute = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
            dst.SupportsSparseBinding = (flags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;

            // Graphics and compute families always support transfers, even if they don't report VK_QUEUE_TRANSFER_BIT.
            dst.SupportsTransfer = (flags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) != 0;

            if (VK_NULL_HANDLE != surface) {
                VkBool32 presentSupported = VK_FALSE;

                if (VK_SUCCESS == vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupported)) {
                    dst.SupportsPresent = presentSupported == VK_TRUE;
                }
            }
        }

        AssignQueueFamilies(caps.Queues);

        return caps;
    }

    RendererVector<std::string> MissingRequirements(const VulkanDeviceCapabilities &capabilities, const DeviceRequirements &requirements) {
        RendererVector<std::string> missing;

        // For a device with such an old version, QueryDevice only reads the identity. All other checks would therefore
        // fail too.
        if (requirements.MinimumApiVersion > capabilities.EffectiveApiVersion) {
            missing.push_back(
                std::format("Vulkan {}.{}", VK_API_VERSION_MAJOR(requirements.MinimumApiVersion), VK_API_VERSION_MINOR(requirements.MinimumApiVersion)));

            return missing;
        }

        for (const char *extension : requirements.Extensions()) {
            if (!capabilities.HasExtension(extension)) missing.emplace_back(extension);
        }

        const VulkanDeviceQueueCapabilities &queues = capabilities.Queues;

        if (kInvalidQueueFamilyIndex == queues.GraphicsFamily) {
            missing.emplace_back("graphics queue family");
        } else if (requirements.RequirePresent && queues.GraphicsFamily != queues.PresentFamily) {
            missing.emplace_back("queue family with both graphics and present");
        }

        for (const RequiredDeviceFeature &feature : kRequiredDeviceFeatures) {
            if (!feature.IsSupported(capabilities)) missing.emplace_back(feature.Name);
        }

        if (requirements.MinimumBindlessTextures > capabilities.Descriptors.MaxBindlessTextures) {
            missing.push_back(std::format("{} bindless textures", requirements.MinimumBindlessTextures));
        }

        return missing;
    }

    u64 ScoreDevice(const VulkanDeviceCapabilities &capabilities) {
        u64 score = 0;

        switch (capabilities.Identity.DeviceType) {
            case DeviceType::DiscreteGPU:
                score += 1'000'000;
                break;
            case DeviceType::IntegratedGPU:
                score += 100'000;
                break;
            case DeviceType::VirtualGPU:
                score += 10'000;
                break;
            case DeviceType::CPU:
                score += 1'000;
                break;
            default:
                break;
        }

        if (capabilities.Features.Bindless) score += 50'000;
        if (capabilities.Queues.SupportsAsyncCompute) score += 20'000;
        if (capabilities.Queues.SupportsAsyncTransfer) score += 20'000;
        if (capabilities.Features.MeshShader) score += 10'000;
        if (capabilities.Features.RayTracingPipeline) score += 10'000;

        return score + (capabilities.Memory.DeviceLocalBytes >> 30);
    }

    std::optional<usize>
    ChooseDevice(std::span<const VulkanDeviceCapabilities> candidates, const DeviceRequirements &requirements, std::string_view nameFilter) {
        std::optional<usize> chosen;
        u64 chosenScore = 0;

        for (usize i = 0; i < candidates.size(); ++i) {
            const std::string_view name = candidates[i].Identity.DeviceName;

            if (!containsIgnoringCase(name, nameFilter)) continue;

            const RendererVector<std::string> missing = MissingRequirements(candidates[i], requirements);

            if (!missing.empty()) {
                VWARN("Skipping physical device {}, which is missing: {}",
                      name,
                      missing | std::views::join_with(std::string_view{ ", " }) | std::ranges::to<std::string>());

                continue;
            }

            const u64 score = ScoreDevice(candidates[i]);

            if (!chosen.has_value() || score > chosenScore) {
                chosen = i;
                chosenScore = score;
            }
        }

        return chosen;
    }

    std::expected<SelectedDevice, StatusCode>
    SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface, const DeviceRequirements &requirements, std::string_view nameFilter) {
        u32 deviceCount = 0;
        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr), StatusCode::FailedToQueryVulkanPhysicalDevices);

        if (0 == deviceCount) {
            return std::unexpected(StatusCode::NoPhysicalDevicesFound);
        }

        RendererVector<VkPhysicalDevice> devices(deviceCount);
        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data()), StatusCode::FailedToQueryVulkanPhysicalDevices);

        // capabilities[i] belongs to candidates[i].
        RendererVector<VkPhysicalDevice> candidates;
        RendererVector<VulkanDeviceCapabilities> capabilities;
        candidates.reserve(deviceCount);
        capabilities.reserve(deviceCount);

        for (const VkPhysicalDevice device : devices) {
            std::expected<VulkanDeviceCapabilities, StatusCode> queried = QueryDevice(device, surface);

            // If one driver is broken, the other devices must still be found.
            if (!queried.has_value()) {
                VWARN("Skipping a physical device that can't be queried. Status code: {}", std::to_underlying(queried.error()));

                continue;
            }

#if defined(VE_DEBUG)
            logCapabilities(*queried);
#endif

            candidates.push_back(device);
            capabilities.push_back(std::move(*queried));
        }

        const std::optional<usize> chosen = ChooseDevice(capabilities, requirements, nameFilter);

        if (!chosen.has_value()) {
            if (nameFilter.empty()) {
                VERROR("None of the {} physical device(s) meet the engine's requirements.", deviceCount);
            } else {
                VERROR("No physical device that meets the engine's requirements has a name containing {:?}.", nameFilter);
            }

            return std::unexpected(StatusCode::NoSuitablePhysicalDeviceFound);
        }

        SelectedDevice selected{
            .PhysicalDevice = candidates[*chosen],
            .Capabilities = std::move(capabilities[*chosen]),
        };
        selected.Capabilities.Normalize();

        VINFO("Selected physical device: {}", static_cast<const char *>(selected.Capabilities.Identity.DeviceName));

        return selected;
    }

    bool HasLabelReader(VkPhysicalDevice device) {
        u32 count = 0;

        if (VK_SUCCESS != vkGetPhysicalDeviceToolProperties(device, &count, nullptr)) {
            return true;
        }

        VkPhysicalDeviceToolProperties empty{};
        empty.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TOOL_PROPERTIES;
        RendererVector<VkPhysicalDeviceToolProperties> tools(count, empty);

        if (VK_SUCCESS != vkGetPhysicalDeviceToolProperties(device, &count, tools.data())) {
            return true;
        }

        return std::ranges::any_of(tools,
                                   [](const VkPhysicalDeviceToolProperties &tool) { return 0 != (tool.purposes & VK_TOOL_PURPOSE_DEBUG_MARKERS_BIT_EXT); });
    }

} // namespace Vulkyrie
