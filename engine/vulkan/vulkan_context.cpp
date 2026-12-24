module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"

// Vulkan's header before GLFW's, or GLFW leaves out `glfwCreateWindowSurface`.
#include <volk.h>
#include <vk_mem_alloc.h>
#include <GLFW/glfw3.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.utilities;
import vulkyrie.core.version;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.resource_types;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;

namespace Vulkyrie {

    namespace {

        RendererVector<const char *> getRequiredInstanceExtensions() {
            u32 requiredExtensionCount = 0;
            const char **glfwExtensions = glfwGetRequiredInstanceExtensions(&requiredExtensionCount);

            return { glfwExtensions, glfwExtensions + requiredExtensionCount };
        }

        RendererVector<const char *> getWantedInstanceLayers(bool enableValidation) {
            RendererVector<const char *> wantedInstanceLayers;

            if (enableValidation) {
                wantedInstanceLayers.push_back("VK_LAYER_KHRONOS_validation");
            }

            return wantedInstanceLayers;
        }

        StatusCode getAvailableInstanceLayers(RendererVector<VkLayerProperties> &layers) {
            u32 layerCount = 0;
            VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateInstanceLayerProperties(&layerCount, nullptr), StatusCode::FailedToQueryVulkanInstanceLayers);

            layers.resize(layerCount);
            VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateInstanceLayerProperties(&layerCount, layers.data()), StatusCode::FailedToQueryVulkanInstanceLayers);

            return StatusCode::Successful;
        }

        StatusCode getAvailableInstanceExtensions(const RendererVector<const char *> &enabledLayers,
                                                  RendererVector<VkExtensionProperties> &availableExtensions) {
            auto appendExtensionsFor = [&](const char *layerName) {
                u32 extensionCount = 0;
                VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateInstanceExtensionProperties(layerName, &extensionCount, nullptr),
                                               StatusCode::FailedToQueryVulkanInstanceExtensions);

                usize offset = availableExtensions.size();
                availableExtensions.resize(offset + extensionCount);
                VE_VK_RETURN_STATUS_ON_FAILURE(vkEnumerateInstanceExtensionProperties(layerName, &extensionCount, availableExtensions.data() + offset),
                                               StatusCode::FailedToQueryVulkanInstanceExtensions);

                return StatusCode::Successful;
            };

            VE_RETURN_ON_FAILURE(appendExtensionsFor(nullptr));

            for (const char *layerName : enabledLayers) {
                VE_RETURN_ON_FAILURE(appendExtensionsFor(layerName));
            }

            return StatusCode::Successful;
        }

        [[nodiscard]] bool hasExtension(const RendererVector<VkExtensionProperties> &availableExtensions, const char *name) {
            return std::ranges::any_of(availableExtensions,
                                       [name](const VkExtensionProperties &extension) { return 0 == std::strcmp(extension.extensionName, name); });
        }

        StatusCode validateRequiredInstanceExtensions(const RendererVector<VkExtensionProperties> &availableExtensions,
                                                      const RendererVector<const char *> &requiredExtensions) {
            for (const char *requiredExtensionName : requiredExtensions) {
                if (!hasExtension(availableExtensions, requiredExtensionName)) {
                    VERROR("Could not find required Vulkan instance extension: {}", requiredExtensionName);

                    return StatusCode::FailedToFindRequiredVulkanInstanceExtension;
                }

                VINFO("Found required Vulkan instance extension: {}", requiredExtensionName);
            }

            return StatusCode::Successful;
        }

        VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                     [[maybe_unused]] VkDebugUtilsMessageTypeFlagsEXT type,
                                                     const VkDebugUtilsMessengerCallbackDataEXT *data,
                                                     void *userData) {

            const LogLevel logLevel = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT     ? LogLevel::Error
                                      : severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? LogLevel::Warn
                                      : severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT    ? LogLevel::Info
                                                                                                   : LogLevel::Debug;

            switch (logLevel) {
                case LogLevel::Error:
                    static_cast<std::atomic<u32> *>(userData)->fetch_add(1, std::memory_order_relaxed);
                    VERROR("[Renderer] {}", data->pMessage);
                    break;
                case LogLevel::Warn:
                    VWARN("[Renderer] {}", data->pMessage);
                    break;
                case LogLevel::Info:
                    VINFO("[Renderer] {}", data->pMessage);
                    break;
                default:
                    VDEBUG("[Renderer] {}", data->pMessage);
                    break;
            }

            return VK_FALSE;
        }

        void VKAPI_PTR onVmaDeviceMemoryAllocate([[maybe_unused]] VmaAllocator allocator,
                                                 [[maybe_unused]] u32 memoryType,
                                                 [[maybe_unused]] VkDeviceMemory memory,
                                                 VkDeviceSize size,
                                                 [[maybe_unused]] void *userData) {
            MemoryTracker::OnAllocation(MemoryTag::GpuVram, static_cast<i64>(size));
        }

        void VKAPI_PTR onVmaDeviceMemoryFree([[maybe_unused]] VmaAllocator allocator,
                                             [[maybe_unused]] u32 memoryType,
                                             [[maybe_unused]] VkDeviceMemory memory,
                                             VkDeviceSize size,
                                             [[maybe_unused]] void *userData) {
            MemoryTracker::OnFree(MemoryTag::GpuVram, static_cast<i64>(size));
        }

        RendererVector<VkLayerSettingEXT> getLayerSettings(const ValidationConfig &config) {
            return {
                { "VK_LAYER_KHRONOS_validation", "validate_core", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.Core },
                { "VK_LAYER_KHRONOS_validation", "thread_safety", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.ThreadSafety },
                { "VK_LAYER_KHRONOS_validation", "validate_sync", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.Sync },
                { "VK_LAYER_KHRONOS_validation", "syncval_submit_time_validation", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.SyncSubmitTime },
                { "VK_LAYER_KHRONOS_validation", "gpuav_enable", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.GpuAV },
                { "VK_LAYER_KHRONOS_validation", "gpuav_select_instrumented_shaders", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.GpuAVSelectiveShaders },
                { "VK_LAYER_KHRONOS_validation", "validate_best_practices", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.BestPractices },
                { "VK_LAYER_KHRONOS_validation", "printf_enable", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &config.DebugPrintf },
            };
        }

        ValidationConfig createValidationConfig(const DeviceCreationInfo &info) {
            const ValidationSettings &settings = info.ValidationSettings;

            return {
                .Core = settings.Has("core"),
                .ThreadSafety = settings.Has("thread_safety"),
                .Sync = settings.Has("sync"),
                .SyncSubmitTime = settings.Has("sync_submit_time"),
                .GpuAV = settings.Has("gpuav"),
                .GpuAVSelectiveShaders = settings.Has("gpuav_selective_shaders"),
                .BestPractices = settings.Has("best_practices"),
                .DebugPrintf = settings.Has("debug_printf"),
            };
        }

    } // namespace

    VulkanContext::VulkanContext(const DeviceCreationInfo &info)
        : mDeviceCreationInfo(info)
        , mValidationConfig(createValidationConfig(mDeviceCreationInfo)) {
    }

    VulkanContext::~VulkanContext() {
        // Wait for the device to be idle.
        if (VK_NULL_HANDLE != mVkDevice) {
            vkDeviceWaitIdle(mVkDevice);
        }

        // Device functions are null until a device exists.
        // TODO: Will need to be moved
        if (VK_NULL_HANDLE != mVkDevice) {
            // Destroy timeline semaphore.
            // vkDestroySemaphore(mVkDevice, mVkTimelineSemaphore, mHostAllocator.Callbacks());

            for (auto &resources : mFrameResources) {
                // if (VK_NULL_HANDLE != resources.ImageAcquiredSemaphore) {
                //     vkDestroySemaphore(mVkDevice, resources.ImageAcquiredSemaphore, mHostAllocator.Callbacks());
                // }

                if (VK_NULL_HANDLE != resources.CommandPool) {
                    vkDestroyCommandPool(mVkDevice, resources.CommandPool, mHostAllocator.Callbacks());
                }
            }

            // Destroy pipeline layout.
            // vkDestroyPipelineLayout(mVkDevice, mVkPipelineLayout, mHostAllocator.Callbacks());
            mPipelineBuilder.Destroy();

            // Destroy graphics pipeline.
            vkDestroyPipeline(mVkDevice, mVkGraphicsPipeline, mHostAllocator.Callbacks());

            // Destroy shader modules.
            vkDestroyShaderModule(mVkDevice, mVkVertexShaderModule, mHostAllocator.Callbacks());
            vkDestroyShaderModule(mVkDevice, mVkFragmentShaderModule, mHostAllocator.Callbacks());
        }

        // TODO: Will need to be moved
        {
            // Destroy the depth image allocation.
            mSwapchain.Destroy();
            destroySwapchain();
        }

        // Destroy Vulkan memory allocator instance.
        if (VK_NULL_HANDLE != mVmaAllocator) {
            vmaDestroyAllocator(mVmaAllocator);

            mVmaAllocator = VK_NULL_HANDLE;
        }

        // Destroy logical device.
        if (VK_NULL_HANDLE != mVkDevice) {
            // Destroy the queue timeline semaphores.
            mTransferQueue.Release();
            mComputeQueue.Release();
            mGraphicsQueue.Release();

            vkDestroyDevice(mVkDevice, mHostAllocator.Callbacks());

            mVkDevice = VK_NULL_HANDLE;
        }

        // Destroy surface.
        if (VK_NULL_HANDLE != mVkInstance && VK_NULL_HANDLE != mVkSurface) {
            vkDestroySurfaceKHR(mVkInstance, mVkSurface, mHostAllocator.Callbacks());

            mVkSurface = VK_NULL_HANDLE;
        }

        // Destroy the message callback and the instance.
        if (VK_NULL_HANDLE != mVkInstance) {
            if (VK_NULL_HANDLE != mVkDebugMessenger) {
                vkDestroyDebugUtilsMessengerEXT(mVkInstance, mVkDebugMessenger, mHostAllocator.Callbacks());

                mVkDebugMessenger = VK_NULL_HANDLE;
            }

            vkDestroyInstance(mVkInstance, mHostAllocator.Callbacks());

            mVkInstance = VK_NULL_HANDLE;
        }

        // Finally, unload Volk.
        volkFinalize();
    }

    StatusCode VulkanContext::Initialize() {
        // Create Vulkan instance.
        VE_RETURN_ON_FAILURE(createInstance());

        // Try to create Window surface.
        VE_RETURN_ON_FAILURE(createSurface());

        // Try and select suitable physical device.
        VE_RETURN_ON_FAILURE(selectPhysicalDevice());

        // Try to create a logical device and get queues.
        VE_RETURN_ON_FAILURE(createLogicalDevice());

        // Try to initialize Vulkan memory allocator.
        VE_RETURN_ON_FAILURE(initializeVulkanMemoryAllocator());

        // Try to create swapchain.
        VE_RETURN_ON_FAILURE(createSwapchain());

        // Try to create shader module and the graphics pipeline.
        VE_RETURN_ON_FAILURE(createGraphicsPipeline());

        // Create synchronization resources.
        VE_RETURN_ON_FAILURE(createSynchronizationResources());

        // Create command pool nad buffer.
        VE_RETURN_ON_FAILURE(createCommandBuffers());

        mContextCreated = true;

        return StatusCode::Successful;
    }

    void VulkanContext::WaitIdle() const {
        mGraphicsQueue.AssertThread();
        vkDeviceWaitIdle(mVkDevice);
    }

    ResourceMemoryRequirements VulkanContext::GetImageMemoryRequirements(const TextureDescriptor &descriptor) const {
        // VkMemoryRequirements2 memoryRequirements2{};
        // memoryRequirements2.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
        //
        // VkImageCreateInfo imageCreateInfo{
        //     .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        //     .pNext = nullptr,
        //     .flags = 0,
        //     .imageType = VK_IMAGE_TYPE_2D,
        //     .format = VK_FORMAT_R8G8B8A8_UNORM,
        //     .extent = { .width = 1920, .height = 1080, .depth = 1 },
        //     .mipLevels = 1,
        //     .arrayLayers = 1,
        //     .samples = VK_SAMPLE_COUNT_1_BIT,
        //     .tiling = VK_IMAGE_TILING_OPTIMAL,
        //     .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        //     .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        //     .queueFamilyIndexCount = 0,
        //     .pQueueFamilyIndices = nullptr,
        //     .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        // };
        //
        // VkDeviceImageMemoryRequirements imageMemoryRequirements{};
        // imageMemoryRequirements.sType = VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS;
        // imageMemoryRequirements.pCreateInfo = &imageCreateInfo;
        // // TODO: This is not correct, needs to be set dynamically.
        // imageMemoryRequirements.planeAspect = VK_IMAGE_ASPECT_NONE;
        //
        // vkGetDeviceImageMemoryRequirements(mVkDevice, &imageMemoryRequirements, &memoryRequirements2);
        //
        // return ResourceMemoryRequirements{
        //     .Size = static_cast<u64>(memoryRequirements2.memoryRequirements.size),
        //     .Alignment = static_cast<u64>(memoryRequirements2.memoryRequirements.alignment),
        //     .MemoryTypeBits = memoryRequirements2.memoryRequirements.memoryTypeBits,
        // };

        return ResourceMemoryRequirements{
            .Size = EstimateTextureBytes(descriptor),
            .Alignment = 256,
            .MemoryTypeBits = 0,
        };
    }

    ResourceMemoryRequirements VulkanContext::GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const {
        // TODO: vkGetDeviceBufferMemoryRequirements, as above.
        return ResourceMemoryRequirements{ .Size = descriptor.Size, .Alignment = 256 };
    }

    VulkanImage VulkanContext::CreateImage(const TextureDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    VulkanBuffer VulkanContext::CreateBuffer(const BufferDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    VulkanSampler VulkanContext::CreateSampler(const SamplerDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    VulkanShaderModule VulkanContext::CreateShaderModule(const ShaderBlob &blob) {
        (void)blob;
        return {};
    }

    VulkanPipeline VulkanContext::CreateGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    VulkanPipeline VulkanContext::CreateComputePipeline(const ComputePipelineDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    void VulkanContext::DestroyImage(VulkanImage image) {
        // TODO: vkDestroyImage / free the allocation once images are real.
        (void)image;
    }

    void VulkanContext::DestroyBuffer(VulkanBuffer buffer) {
        // TODO: vkDestroyBuffer / free the allocation once buffers are real.
        (void)buffer;
    }

    void VulkanContext::DestroySampler(VulkanSampler sampler) {
        // TODO: vkDestroySampler.
        (void)sampler;
    }

    void VulkanContext::DestroyShaderModule(VulkanShaderModule shaderModule) {
        // TODO: vkDestroyShaderModule.
        (void)shaderModule;
    }

    void VulkanContext::DestroyPipeline(VulkanPipeline pipeline) {
        // TODO: vkDestroyPipeline.
        (void)pipeline;
    }

    StatusCode VulkanContext::SetDebugName(StaticString name, VkObjectType objectType, u64 objectHandle) {
        if (VK_NULL_HANDLE == mVkDevice || 0 == objectHandle) {
            return StatusCode::FailedToCreateVulkanObjectDebugName;
        }

        // Null when the debug utils extension isn't available. Names are only for tools, so that isn't a failure.
        if (nullptr == vkSetDebugUtilsObjectNameEXT) {
            return StatusCode::Successful;
        }

        const VkDebugUtilsObjectNameInfoEXT debugObjectNameCreateInfo{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
            .pNext = VK_NULL_HANDLE,
            .objectType = static_cast<VkObjectType>(objectType),
            .objectHandle = objectHandle,
            .pObjectName = name.Data(),
        };

        VE_VK_RETURN_STATUS_ON_FAILURE(vkSetDebugUtilsObjectNameEXT(mVkDevice, &debugObjectNameCreateInfo), StatusCode::FailedToCreateVulkanObjectDebugName);

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createInstance() {
        // Try to initialize Volk.
        VE_VK_RETURN_STATUS_ON_FAILURE(volkInitialize(), StatusCode::FailedToInitializeVolk);

        RendererVector<VkLayerProperties> availableLayers;
        VE_RETURN_ON_FAILURE(getAvailableInstanceLayers(availableLayers));

        const InstanceLayerSelection layers = SelectInstanceLayers(getWantedInstanceLayers(mDeviceCreationInfo.ValidationSettings.Enabled), availableLayers);

        for ([[maybe_unused]] const char *layerName : layers.Missing) {
            VWARN("Vulkan layer {} isn't installed, so nothing checks the renderer's Vulkan calls. Install the Vulkan validation layers to enable it.",
                  layerName);
        }

        RendererVector<VkExtensionProperties> availableExtensions;
        VE_RETURN_ON_FAILURE(getAvailableInstanceExtensions(layers.Enabled, availableExtensions));

        RendererVector<const char *> instanceExtensions = getRequiredInstanceExtensions();
        VE_RETURN_ON_FAILURE(validateRequiredInstanceExtensions(availableExtensions, instanceExtensions));

        // Carries object names in every build, and validation messages when validation is on.
        const bool hasDebugUtils = hasExtension(availableExtensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

        if (hasDebugUtils) {
            instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            VWARN("Vulkan extension {} isn't available, so GPU objects have no names and validation messages aren't shown.", VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }

        const bool showsMessages = hasDebugUtils && mDeviceCreationInfo.ValidationSettings.Enabled;

        const ApplicationInfo &appInfo = mDeviceCreationInfo.ApplicationInfo;

        // Vulkan Application and instance creation info.
        VkApplicationInfo applicationInfo{};
        applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        applicationInfo.pApplicationName = appInfo.Name.Data();
        applicationInfo.applicationVersion = VK_MAKE_VERSION(appInfo.Version.Major, appInfo.Version.Minor, appInfo.Version.Patch);
        applicationInfo.pEngineName = kEngineName.Data();
        applicationInfo.engineVersion = VK_MAKE_VERSION(kEngineMajorVersion, kEngineMinorVersion, kEnginePatchVersion);
        applicationInfo.apiVersion = VULKAN_API_VERSION;

        VkInstanceCreateInfo instanceCreateInfo{};
        instanceCreateInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instanceCreateInfo.pApplicationInfo = &applicationInfo;
        instanceCreateInfo.enabledLayerCount = static_cast<u32>(layers.Enabled.size());
        instanceCreateInfo.ppEnabledLayerNames = layers.Enabled.data();
        instanceCreateInfo.enabledExtensionCount = static_cast<u32>(instanceExtensions.size());
        instanceCreateInfo.ppEnabledExtensionNames = instanceExtensions.data();

        // The loader walks instanceCreateInfo.pNext inside vkCreateInstance,
        // so the chain and everything it points at has to live until that call returns.
        // Hence declared here rather than inside the branch below.
        VkDebugUtilsMessengerCreateInfoEXT debugMessengerCreateInfo{};
        debugMessengerCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        debugMessengerCreateInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debugMessengerCreateInfo.messageType =
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debugMessengerCreateInfo.pfnUserCallback = debugCallback;
        debugMessengerCreateInfo.pUserData = &mValidationErrorCount;

        RendererVector<VkLayerSettingEXT> layerSettings;

        VkLayerSettingsCreateInfoEXT layerSettingsCreateInfo{};
        layerSettingsCreateInfo.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;

        if (showsMessages) {
            layerSettingsCreateInfo.pNext = &debugMessengerCreateInfo;
            instanceCreateInfo.pNext = &debugMessengerCreateInfo;
        }

        if (!layers.Enabled.empty()) {
            layerSettings = getLayerSettings(mValidationConfig);

            layerSettingsCreateInfo.settingCount = static_cast<u32>(layerSettings.size());
            layerSettingsCreateInfo.pSettings = layerSettings.data();

            instanceCreateInfo.pNext = &layerSettingsCreateInfo;
        }

        // Try to create vulkan instance.
        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateInstance(&instanceCreateInfo, mHostAllocator.Callbacks(), &mVkInstance),
                                       StatusCode::FailedToCreateVulkanInstance);

        // Initialize instance level functions only.
        // NOTE: The following will not load device specific functions pointers.
        // Those are loaded by volkLoadDevice(mVkDevice) call after logical device creation.
        volkLoadInstanceOnly(mVkInstance);

        // The messenger linked to instanceCreateInfo only covers vkCreateInstance and vkDestroyInstance.
        if (showsMessages &&
            VK_SUCCESS != vkCreateDebugUtilsMessengerEXT(mVkInstance, &debugMessengerCreateInfo, mHostAllocator.Callbacks(), &mVkDebugMessenger)) {
            VWARN("Can't register the Vulkan message callback, so validation messages won't be shown.");
        }

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createSurface() {
        auto *window = static_cast<GLFWwindow *>(mDeviceCreationInfo.WindowHandle.NativeWindow);
        VE_VK_RETURN_STATUS_ON_FAILURE(glfwCreateWindowSurface(mVkInstance, window, mHostAllocator.Callbacks(), &mVkSurface),
                                       StatusCode::FailedToCreateSurface);

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::selectPhysicalDevice() {
        std::expected<SelectedDevice, StatusCode> selected = SelectPhysicalDevice(mVkInstance, mVkSurface, mDeviceRequirements);

        if (!selected.has_value()) {
            return selected.error();
        }

        mVkPhysicalDevice = selected->PhysicalDevice;
        mCapabilities = std::move(selected->Capabilities);

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createLogicalDevice() {
        RendererVector<u32> uniqueFamilies;
        f32 priority{ 1.0f };

        const auto addFamily = [&](const u32 familyIndex) {
            if (kInvalidQueueFamilyIndex == familyIndex) {
                return;
            }

            if (std::ranges::find(uniqueFamilies, familyIndex) != uniqueFamilies.end()) {
                return;
            }

            uniqueFamilies.push_back(familyIndex);
        };

        addFamily(mCapabilities.Queues.GraphicsFamily);
        addFamily(mCapabilities.Queues.ComputeFamily);
        addFamily(mCapabilities.Queues.TransferFamily);
        addFamily(mCapabilities.Queues.PresentFamily);

        RendererVector<VkDeviceQueueCreateInfo> queueCreateInfos;
        queueCreateInfos.reserve(uniqueFamilies.size());

        for (const auto familyIndex : uniqueFamilies) {
            VkDeviceQueueCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            info.queueCount = 1;
            info.queueFamilyIndex = familyIndex;
            info.pQueuePriorities = &priority;

            queueCreateInfos.push_back(info);
        }

        DeviceFeatureChain enabledFeatures;
        EnableRequiredFeatures(enabledFeatures);

        const void *featureChain = &enabledFeatures.Core;

        const std::span<const char *const> requiredExtensions = mDeviceRequirements.Extensions();
        RendererVector<const char *> enabledExtensions(requiredExtensions.begin(), requiredExtensions.end());

        // Optional, and only ever additive: a device that does not offer it still creates.
        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT enabledPipelineLibraryFeatures{};

        if (mCapabilities.Features.GraphicsPipelineLibrary) {
            enabledExtensions.push_back(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
            enabledExtensions.push_back(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);

            enabledPipelineLibraryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT;
            enabledPipelineLibraryFeatures.pNext = &enabledFeatures.Core;
            enabledPipelineLibraryFeatures.graphicsPipelineLibrary = VK_TRUE;
            featureChain = &enabledPipelineLibraryFeatures;
        }

        VkDeviceCreateInfo deviceCreateInfo{};
        deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        deviceCreateInfo.pNext = featureChain;
        deviceCreateInfo.queueCreateInfoCount = static_cast<u32>(queueCreateInfos.size());
        deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
        deviceCreateInfo.enabledExtensionCount = static_cast<u32>(enabledExtensions.size());
        deviceCreateInfo.ppEnabledExtensionNames = enabledExtensions.data();

        // Create the logical device.
        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateDevice(mVkPhysicalDevice, &deviceCreateInfo, mHostAllocator.Callbacks(), &mVkDevice),
                                       StatusCode::FailedToCreateLogicalDevice);

        // Load device level function pointers.
        // NOTE: volkLoadDevice is recommended for applications that only use 1 vkDevice: https://github.com/zeux/volk#optimizing-device-calls
        volkLoadDevice(mVkDevice);

        return VulkanQueue::CreateAll(this, mCapabilities.Queues, &mHostAllocator, mGraphicsQueue, mComputeQueue, mTransferQueue);
    }

    StatusCode VulkanContext::initializeVulkanMemoryAllocator() {
        const VmaDeviceMemoryCallbacks deviceMemoryCallbacks{
            .pfnAllocate = &onVmaDeviceMemoryAllocate,
            .pfnFree = &onVmaDeviceMemoryFree,
            .pUserData = nullptr,
        };

        VmaVulkanFunctions vmaFunctionInfo{};
        VmaAllocatorCreateInfo allocatorCreateInfo{};
        allocatorCreateInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
        allocatorCreateInfo.physicalDevice = mVkPhysicalDevice;
        allocatorCreateInfo.device = mVkDevice;
        allocatorCreateInfo.pAllocationCallbacks = mHostAllocator.Callbacks();
        allocatorCreateInfo.pDeviceMemoryCallbacks = &deviceMemoryCallbacks;
        allocatorCreateInfo.pVulkanFunctions = &vmaFunctionInfo;
        allocatorCreateInfo.instance = mVkInstance;
        allocatorCreateInfo.vulkanApiVersion = mCapabilities.Identity.ApiVersion;

        // Try to load Vulkan functions from Volk.
        VE_VK_RETURN_STATUS_ON_FAILURE(vmaImportVulkanFunctionsFromVolk(&allocatorCreateInfo, &vmaFunctionInfo),
                                       StatusCode::FailedToLoadVulkanMemoryAllocatorFunctionsFromVolk);

        // Try to initialize VMA allocator instance.
        VE_VK_RETURN_STATUS_ON_FAILURE(vmaCreateAllocator(&allocatorCreateInfo, &mVmaAllocator), StatusCode::FailedToInitializeVulkanMemoryAllocator);

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createGraphicsPipeline() {
        const std::optional<std::vector<std::byte>> vertexShaderBytes = ReadBytesFromFile("assets/shaders/triangle.vert.spv");
        const std::optional<std::vector<std::byte>> fragmentShaderBytes = ReadBytesFromFile("assets/shaders/triangle.frag.spv");

        if (!vertexShaderBytes.has_value() || !fragmentShaderBytes.has_value()) {
            return StatusCode::FailedToReadSpirvShader;
        }

        // Create Shader modules.
        // Vertex shader module.
        const VkShaderModuleCreateInfo vertexShaderModuleCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .codeSize = (*vertexShaderBytes).size(),
            .pCode = reinterpret_cast<const u32 *>((*vertexShaderBytes).data()),
        };
        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateShaderModule(mVkDevice, &vertexShaderModuleCreateInfo, mHostAllocator.Callbacks(), &mVkVertexShaderModule),
                                       StatusCode::FailedToCreateVulkanShaderModule);

        // Fragment shader module.
        const VkShaderModuleCreateInfo fragmentShaderModuleCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .codeSize = (*fragmentShaderBytes).size(),
            .pCode = reinterpret_cast<const u32 *>((*fragmentShaderBytes).data()),
        };
        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateShaderModule(mVkDevice, &fragmentShaderModuleCreateInfo, mHostAllocator.Callbacks(), &mVkFragmentShaderModule),
                                       StatusCode::FailedToCreateVulkanShaderModule);

        const ShaderKey vKey{ .SourceHash = 1, .DefineHash = 2, .ShaderStage = ShaderStage::Vertex, .ShaderTarget = ShaderTarget::SpirV };
        const ShaderKey fKey{ .SourceHash = 1, .DefineHash = 2, .ShaderStage = ShaderStage::Fragment, .ShaderTarget = ShaderTarget::SpirV };
        const GraphicsPipelineDescriptor pipelineDescriptor{
            .TaskShader = {},
            .MeshShader = {},
            .VertexShader = vKey,
            .TessellationControlShader = {},
            .TessellationEvaluationShader = {},
            .FragmentShader = fKey,
            .Topology = PrimitiveTopology::TriangleList,
            .PatchControlPoints = 0,
            .Raster = {
                .DepthBiasConstant = 0.0f,
                .DepthBiasSlope = 0.0f,
                .Cull = CullMode::Back,
                .FrontFace = FrontFace::CounterClockwise,
                .FillMode = PolygonFillMode::Fill,
                .DepthClamp = false,
                .DepthBiasEnabled = false,
            },
            .DepthStencil = {
                .DepthTest = false,
                .DepthWrite = false,
                .DepthCompare = CompareOp::Less,
                .StencilTest = false,
            },
            .Blends = {},
            .RenderTargetLayout = {
                .ColorFormats = { Format::BGRA8Unorm },
                .ColorCount = 1,
                .DepthFormat = Format::D32Float,
                .Samples = SampleCount::X1, 
            }, 
            .PushConstantBytes = 0,
            .DebugName = "GraphicsPipeline",
        };

        const std::array<VulkanShaderModule, 2> shaderStages{
            VulkanShaderModule{ .ModuleHandle = mVkVertexShaderModule },
            VulkanShaderModule{ .ModuleHandle = mVkFragmentShaderModule },
        };
        const VulkanPipeline pipeline = mPipelineBuilder.BuildGraphicsPipeline(pipelineDescriptor, shaderStages);

        if (!pipeline.Valid()) {
            VWARN("Failed to create graphics pipeline.");
            return StatusCode::FailedToCreateVulkanGraphicsPipeline;
        }

        mVkGraphicsPipeline = pipeline.PipelineHandle;

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createSynchronizationResources() {
        // for (FrameResources &resources : mFrameResources) {
        //     VkSemaphoreCreateInfo semaphoreInfo{};
        //     semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        //
        //     VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateSemaphore(mVkDevice, &semaphoreInfo, mHostAllocator.Callbacks(), &resources.ImageAcquiredSemaphore),
        //                 StatusCode::FailedToCreateVulkanImageAcquisitionSemaphore);
        // }

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createCommandBuffers() {
        for (FrameResources &resources : mFrameResources) {
            VkCommandPoolCreateInfo commandPoolInfo{};
            commandPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            commandPoolInfo.queueFamilyIndex = mCapabilities.Queues.GraphicsFamily;

            VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateCommandPool(mVkDevice, &commandPoolInfo, mHostAllocator.Callbacks(), &resources.CommandPool),
                                           StatusCode::FailedToCreateCommandPool);

            VkCommandBufferAllocateInfo cmdBufferAllocateInfo{};
            cmdBufferAllocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            cmdBufferAllocateInfo.commandPool = resources.CommandPool;
            cmdBufferAllocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            cmdBufferAllocateInfo.commandBufferCount = 1;

            VE_VK_RETURN_STATUS_ON_FAILURE(vkAllocateCommandBuffers(mVkDevice, &cmdBufferAllocateInfo, &resources.CommandBuffer),
                                           StatusCode::FailedToAllocateCommandBuffer);
        }

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::createSwapchain() {
        const u32 swapchainWidth = mDeviceCreationInfo.FramebufferSize.Width;
        const u32 swapchainHeight = mDeviceCreationInfo.FramebufferSize.Height;

        Extent2D swapchainExtents{ swapchainWidth, swapchainHeight };
        std::expected<VulkanSwapchain, StatusCode> swapchain =
            VulkanSwapchain::Create(this, swapchainExtents, mDeviceCreationInfo.EnableVSync, &mHostAllocator);

        if (!swapchain.has_value()) {
            return swapchain.error();
        }

        mSwapchain = std::move(*swapchain);

        // Try to create depth image.
        VkImageCreateInfo depthImageCreateInfo{};
        depthImageCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        depthImageCreateInfo.imageType = VK_IMAGE_TYPE_2D;
        depthImageCreateInfo.format = DEPTH_FORMAT;
        depthImageCreateInfo.extent = { .width = swapchainWidth, .height = swapchainHeight, .depth = 1 };
        depthImageCreateInfo.mipLevels = 1;
        depthImageCreateInfo.arrayLayers = 1;
        depthImageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        depthImageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        depthImageCreateInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        depthImageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo allocationinfo{};
        allocationinfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        allocationinfo.usage = VMA_MEMORY_USAGE_AUTO;

        VE_VK_RETURN_STATUS_ON_FAILURE(
            vmaCreateImage(mVmaAllocator, &depthImageCreateInfo, &allocationinfo, &mVkDepthImage, &mVmaDepthImageAllocation, nullptr),
            StatusCode::FailedToCreateDepthImage);

        // Try to create depth image view.
        VkImageViewCreateInfo depthImageViewCreateInfo{};
        depthImageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        depthImageViewCreateInfo.image = mVkDepthImage;
        depthImageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        depthImageViewCreateInfo.format = DEPTH_FORMAT;
        depthImageViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        depthImageViewCreateInfo.subresourceRange.levelCount = 1;
        depthImageViewCreateInfo.subresourceRange.layerCount = 1;

        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateImageView(mVkDevice, &depthImageViewCreateInfo, mHostAllocator.Callbacks(), &mVkDepthImageView),
                                       StatusCode::FailedToCreateDepthImageView);

        return StatusCode::Successful;
    }

    void VulkanContext::destroySwapchain() {
        // If the device hasn't been initialized yet,
        // we can't destroy anything.
        if (VK_NULL_HANDLE == mVkDevice) {
            return;
        }

        // Destroy swapchain images and views.
        if (VK_NULL_HANDLE != mVkDepthImageView && VK_NULL_HANDLE != mVkDepthImage) {
            vkDestroyImageView(mVkDevice, mVkDepthImageView, mHostAllocator.Callbacks());
            vmaDestroyImage(mVmaAllocator, mVkDepthImage, mVmaDepthImageAllocation);
            mVkDepthImageView = nullptr;
        }
    }

    void VulkanContext::test() {
        const u32 frameResIndex = static_cast<u32>(frameIndex++ % MaxFramesInFlight);
        const u64 signalValue = nextSignalValue++;
        const u64 waitValue = signalValue - MaxFramesInFlight;

        mGraphicsQueue.WaitValue(waitValue);
        const VkSemaphore graphicsTimeline = mGraphicsQueue.Timeline();

        // now its safe to start recording commands
        FrameResources &res = mFrameResources[frameResIndex];
        vkResetCommandPool(mVkDevice, res.CommandPool, 0);

        // Acquire the swapchain image.
        const VulkanSwapchain::AcquiredImage acquiredImage = mSwapchain.Acquire();

        // begin recording commands
        VkCommandBufferBeginInfo cmdBeginInfo{};
        cmdBeginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        cmdBeginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(res.CommandBuffer, &cmdBeginInfo);

        // transition the color and depth images
        VkImageMemoryBarrier2 barrier1{};
        barrier1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier1.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier1.srcAccessMask = 0;
        barrier1.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier1.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        barrier1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier1.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier1.image = acquiredImage.Image.ImageHandle;
        barrier1.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier1.subresourceRange.baseMipLevel = 0;
        barrier1.subresourceRange.levelCount = 1;
        barrier1.subresourceRange.baseArrayLayer = 0;
        barrier1.subresourceRange.layerCount = 1;

        VkImageMemoryBarrier2 barrier2{};
        barrier2.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier2.pNext = nullptr;
        barrier2.srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT;
        barrier2.srcAccessMask = 0;
        barrier2.dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT; // both specified to control memory access at both stages (write)
        barrier2.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier2.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier2.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        barrier2.image = mVkDepthImage;
        barrier2.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        barrier2.subresourceRange.baseMipLevel = 0;
        barrier2.subresourceRange.levelCount = 1;
        barrier2.subresourceRange.baseArrayLayer = 0;
        barrier2.subresourceRange.layerCount = 1;
        RendererVector<VkImageMemoryBarrier2> layoutBarriers{ barrier1, barrier2 };

        VkDependencyInfo depInfo{};
        depInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        depInfo.imageMemoryBarrierCount = static_cast<u32>(layoutBarriers.size());
        depInfo.pImageMemoryBarriers = layoutBarriers.data();
        vkCmdPipelineBarrier2(res.CommandBuffer, &depInfo);

        // setup the attachments (color and depth) and begin rendering (dynamic)
        VkRenderingAttachmentInfo colorAttachInfo{};
        colorAttachInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachInfo.imageView = acquiredImage.Image.ImageViewHandle;
        colorAttachInfo.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachInfo.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // clear the image
        colorAttachInfo.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // keep data for presentation
        colorAttachInfo.clearValue.color = { { 0.01f, 0.01f, 0.01f, 1 } };

        VkRenderingAttachmentInfo depthAttachInfo{};
        depthAttachInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthAttachInfo.imageView = mVkDepthImageView;
        depthAttachInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAttachInfo.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;       // clear the depth data
        depthAttachInfo.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // don't care after rendering
        depthAttachInfo.clearValue.depthStencil = { 1.0f, 0 };

        const u32 swapchainWidth = mDeviceCreationInfo.FramebufferSize.Width;
        const u32 swapchainHeight = mDeviceCreationInfo.FramebufferSize.Height;

        VkRenderingInfo renderingInfo{};
        renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        renderingInfo.renderArea = { .offset{ .x = 0, .y = 0 }, .extent{ .width = swapchainWidth, .height = swapchainHeight } };
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &colorAttachInfo;
        renderingInfo.pDepthAttachment = &depthAttachInfo;

        // begin dynamic rendering
        vkCmdBeginRendering(res.CommandBuffer, &renderingInfo);
        {
            // set the viewport and scissor state
            VkViewport viewport{};
            viewport.x = 0;
            viewport.y = 0;
            viewport.width = static_cast<f32>(swapchainWidth);
            viewport.height = static_cast<f32>(swapchainHeight);
            viewport.minDepth = 0.0f;
            viewport.maxDepth = 1.0f;
            vkCmdSetViewport(res.CommandBuffer, 0, 1, &viewport);

            VkRect2D scissor{ .offset{ .x = 0, .y = 0 }, .extent{ .width = swapchainWidth, .height = swapchainHeight } };
            vkCmdSetScissor(res.CommandBuffer, 0, 1, &scissor);

            // draw our triangle
            vkCmdBindPipeline(res.CommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, mVkGraphicsPipeline);
            vkCmdDraw(res.CommandBuffer, 3, 1, 0, 0);
        }
        // end dynamic rendering
        vkCmdEndRendering(res.CommandBuffer);

        // transition the image from color attachment to presentation so we can show it
        VkImageMemoryBarrier2 presentLayoutBarrier{};
        presentLayoutBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        presentLayoutBarrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        presentLayoutBarrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        presentLayoutBarrier.dstStageMask =
            VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT; // presentation engine reads outside the pipeline; this just needs to be ordered last
        presentLayoutBarrier.dstAccessMask = 0;
        presentLayoutBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        presentLayoutBarrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        presentLayoutBarrier.image = acquiredImage.Image.ImageHandle;
        presentLayoutBarrier.subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        VkDependencyInfo presentDepInfo{};
        presentDepInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        presentDepInfo.imageMemoryBarrierCount = 1;
        presentDepInfo.pImageMemoryBarriers = &presentLayoutBarrier;
        vkCmdPipelineBarrier2(res.CommandBuffer, &presentDepInfo);

        vkEndCommandBuffer(res.CommandBuffer);

        // ensure swapchain image is actually viable to start color output
        VkSemaphoreSubmitInfo imageAcquireWaitInfo{};
        imageAcquireWaitInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        imageAcquireWaitInfo.semaphore = acquiredImage.AcquireSemaphore;
        imageAcquireWaitInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT; // wait before drawing to image
                                                                                          // signal that the image can be presented

        // render work completion signal
        VkSemaphoreSubmitInfo semSignal1{};
        semSignal1.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        semSignal1.semaphore = acquiredImage.PresentSemaphore;
        semSignal1.stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;

        // entire frame is completed (timeline)
        VkSemaphoreSubmitInfo semSignal2{};
        semSignal2.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        semSignal2.semaphore = graphicsTimeline;
        semSignal2.value = signalValue;
        semSignal2.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        RendererVector<VkSemaphoreSubmitInfo> semaphoreSignals{ semSignal1, semSignal2 };

        VkCommandBufferSubmitInfo cmdSubmitInfo{};
        cmdSubmitInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cmdSubmitInfo.commandBuffer = res.CommandBuffer;

        VkSubmitInfo2 submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submitInfo.waitSemaphoreInfoCount = 1;
        submitInfo.pWaitSemaphoreInfos = &imageAcquireWaitInfo; // ensure the image is ready
        submitInfo.commandBufferInfoCount = 1;
        submitInfo.pCommandBufferInfos = &cmdSubmitInfo;
        submitInfo.signalSemaphoreInfoCount = static_cast<u32>(semaphoreSignals.size());
        submitInfo.pSignalSemaphoreInfos = semaphoreSignals.data();
        vkQueueSubmit2(mGraphicsQueue.Handle(), 1, &submitInfo, VK_NULL_HANDLE);

        // present the image
        const bool success = mSwapchain.Present(acquiredImage.Index, acquiredImage.PresentSemaphore);
        (void)success;
    }

} // namespace Vulkyrie
