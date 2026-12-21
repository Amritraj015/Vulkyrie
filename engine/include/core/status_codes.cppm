module;

#include "vulkyrie_macros.h"

#include <cstdint>

export module vulkyrie.core.status_codes;

export namespace Vulkyrie {
    /** @brief This `enum` defines status codes to represent various operation results. */
    enum class StatusCode : int32_t {
        Successful = 0,
        InvalidApplication,
        FailedToInitializeLogger,
        UnsupportedLoggerType,
        FailedToInitializeGLFW,
        FailedToCreateWindow,
        UnsupportedGraphicsAPI,
        RendererAlreadyInitialized,
        FailedToInitializeRendererContext,
        FailedToInitializeGLAD,
        FailedToCompileShaderProgram,
        JobSystemAlreadyInitialized,
        FailedToInitializeVolk,
        FailedToCreateVulkanInstance,
        FailedToQueryVulkanInstanceLayers,
        FailedToFindRequiredVulkanInstanceLayer,
        FailedToQueryVulkanInstanceExtensions,
        FailedToFindRequiredVulkanInstanceExtension,
        NoPhysicalDevicesFound,
        NoSuitablePhysicalDeviceFound,
        FailedToQueryVulkanDeviceExtensions,
        FailedToFindRequiredVulkanDeviceExtension,
        FailedToCreateSurface,
        FailedToQueryVulkanPhysicalDevices,
        FailedToQueryVulkanLogicalDevices,
        FailedToCreateLogicalDevice,
        FailedToCreateVulkanObjectDebugName,
        FailedToGetVulkanGraphicsQueue,
        FailedToGetVulkanTransferQueue,
        FailedToGetVulkanComputeQueue,
        FailedToGetPresentQueue,
        FailedToLoadVulkanMemoryAllocatorFunctionsFromVolk,
        FailedToInitializeVulkanMemoryAllocator,
        FailedToQueryPhysicalDeviceSurfaceCapabilities,
        FailedToQueryPhysicalDeviceSurfaceFormats,
        FailedToQueryPhysicalDevicePresentModes,
        RequiredSwapchainSurfaceFormatNotSupported,
        RequiredSwapchainImageUsageNotSupported,
        RequiredSwapchainCompositeAlphaNotSupported,
        InvalidSizeForVulkanSwapchain,
        FailedToCreateVulkanSwapchain,
        FailedToGetVulkanSwapchainImages,
        FailedToCreateVulkanSwapchainImageView,
        FailedToCreateVulkanPresentSemaphore,
        FailedToCreateVulkanAcquireSwapchainImageSemaphore,
        FailedToCreateDepthImage,
        FailedToCreateDepthImageView,
        FailedToReadSpirvShader,
        FailedToCreateVulkanShaderModule,
        FailedToCreateVulkanPipelineLayout,
        FailedToCreateVulkanPipelineLayoutPushConstantByteLimitExceeded,
        FailedToCreateVulkanGraphicsPipeline,
        FailedToCreateVulkanImageAcquisitionSemaphore,
        FailedToCreateCommandPool,
        FailedToAllocateCommandBuffer,
        FailedToCreateVulkanWaitInfoForTimelineSemaphore,

    };
} // namespace Vulkyrie
