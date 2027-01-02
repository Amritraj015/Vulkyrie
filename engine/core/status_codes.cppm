module;

#include <cstdint>

export module vulkyrie.core.status_codes;

import std;

export namespace Vulkyrie {

    /** @brief This `enum` defines status codes to represent various operation results. */
    enum class StatusCode : int32_t {
        Successful = 0,
        InvalidApplication,
        FailedToInitializeLogger,
        UnsupportedLoggerType,
        InvalidCommandLineArgs,
        FailedToInitializeGLFW,
        FailedToCreateWindow,
        UnsupportedGraphicsAPI,
        RendererAlreadyInitialized,
        FailedToInitializeRendererContext,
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
        CannotCreateSurfaceWithoutWindowHandle,
        FailedToCreateSurface,
        FailedToQueryVulkanPhysicalDevices,
        FailedToQueryVulkanLogicalDevices,
        FailedToCreateLogicalDevice,
        FailedToCreateVulkanObjectDebugName,
        FailedToGetVulkanQueue,
        FailedToGetVulkanGraphicsQueue,
        FailedToGetVulkanTransferQueue,
        FailedToGetVulkanComputeQueue,
        FailedToCreateQueueTimelineSemaphore,
        FailedToCreateGraphicsQueueTimelineSemaphore,
        FailedToCreateComputeQueueTimelineSemaphore,
        FailedToCreateTransferQueueTimelineSemaphore,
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
        FailedToCreateVulkanImage,
        FailedToCreateVulkanImageView,
        FailedToGetVulkanSwapchainImages,
        FailedToCreateVulkanSwapchainImageView,
        FailedToCreateVulkanPresentSemaphore,
        FailedToCreateVulkanAcquireSwapchainImageSemaphore,
        FailedToReadSpirvShader,
        FailedToCreateVulkanShaderModule,
        FailedToCreateVulkanPipelineLayout,
        FailedToCreateVulkanPipelineLayoutPushConstantByteLimitExceeded,
        FailedToCreateVulkanGraphicsPipeline,
        FailedToCreateVulkanComputePipeline,
        FailedToCreateVulkanImageAcquisitionSemaphore,
        FailedToCreateCommandPool,
        FailedToAllocateCommandBuffer,
        FailedToCreateVulkanWaitInfoForTimelineSemaphore,
        FailedToReadbackVulkanImage,
        FailedToCreateVulkanBuffer,
        FailedToCreateVulkanSampler,
        FailedToCreateVulkanDescriptorSetLayout,
        FailedToCreateVulkanDescriptorPool,
        FailedToAllocateVulkanDescriptorSet,
        DescriptorHeapFull,
        FailedToLoadSpirvShaders,
        FailedToReflectSpirvShader,
        ShaderLibraryAlreadyLoaded,
        ShaderNotFound,
        GraphicsDeviceLost,
    };

    /** @brief A value, or the status code that says why there isn't one.
     * @tparam T The type of the value. */
    template <typename T> using Expected = std::expected<T, StatusCode>;

} // namespace Vulkyrie
