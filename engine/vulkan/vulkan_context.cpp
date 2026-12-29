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
import vulkyrie.core.utilities.uuid;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.resource_types;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.core.utilities.hash_builder;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.captured_image;
import vulkyrie.rhi.shader_types;

namespace Vulkyrie {

    namespace {

        inline constexpr StaticString PIPELINE_CACHE_FILE_NAME = "pipeline_cache.bin";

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

        // Turn off presentation if we are in headless mode.
        mDeviceRequirements.RequirePresent = !mDeviceCreationInfo.Headless;
    }

    VulkanContext::~VulkanContext() {
        // Wait for the device to be idle.
        if (VK_NULL_HANDLE != mVkDevice) {
            vkDeviceWaitIdle(mVkDevice);
        }

        // Device functions are null until a device exists.
        // TODO: Will need to be moved
        if (VK_NULL_HANDLE != mVkDevice) {
            // Save the pipeline cache, then destroy it.
            savePipelineCache();
            vkDestroyPipelineCache(mVkDevice, mVkPipelineCache, mHostAllocator.Callbacks());

            mVkPipelineCache = VK_NULL_HANDLE;

            // Destroy pipeline layout.
            mPipelineBuilder.Destroy();

            // Destroy graphics pipeline.
            DestroyPipeline(mGraphicsPipeline);

            // Destroy shader modules.
            DestroyShaderModule(mVertexShaderModule);
            DestroyShaderModule(mFragmentShaderModule);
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
        destroySurface();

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

        // Try to create Window surface if presentation is required.
        if (mDeviceRequirements.RequirePresent) {
            VE_RETURN_ON_FAILURE(createSurface());
        }

        // Try and select suitable physical device.
        VE_RETURN_ON_FAILURE(selectPhysicalDevice());

        // Try to create a logical device and get queues.
        VE_RETURN_ON_FAILURE(createLogicalDevice());

        // Try to initialize Vulkan memory allocator.
        VE_RETURN_ON_FAILURE(initializeVulkanMemoryAllocator());

        // Try read or create the pipeline cache if the cache directory is set.
        // This should not stop startup.
        createPipelineCache();

        // Try to create shader module and the graphics pipeline.
        VE_RETURN_ON_FAILURE(createGraphicsPipeline());

        mContextCreated = true;

        return StatusCode::Successful;
    }

    void VulkanContext::WaitIdle() const {
        mGraphicsQueue.AssertThread();
        vkDeviceWaitIdle(mVkDevice);
    }

    StatusCode VulkanContext::RecreateSurface() {
        // Destroy the current surface.
        destroySurface();

        // Try to create a new surface.
        return createSurface();
    }

    ResourceMemoryRequirements VulkanContext::GetImageMemoryRequirements(const TextureDescriptor &descriptor) const {
        const VkImageCreateInfo imageCreateInfo = ToVkImageCreateInfo(descriptor);

        VkDeviceImageMemoryRequirements query{};
        query.sType = VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS;
        query.pCreateInfo = &imageCreateInfo;

        VkMemoryRequirements2 memoryRequirements{};
        memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;

        vkGetDeviceImageMemoryRequirements(mVkDevice, &query, &memoryRequirements);

        return ResourceMemoryRequirements{
            .Size = memoryRequirements.memoryRequirements.size,
            .Alignment = memoryRequirements.memoryRequirements.alignment,
            .MemoryTypeBits = memoryRequirements.memoryRequirements.memoryTypeBits,
        };
    }

    ResourceMemoryRequirements VulkanContext::GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const {
        const VkBufferCreateInfo bufferCreateInfo = ToVkBufferCreateInfo(descriptor);

        VkDeviceBufferMemoryRequirements query{
            .sType = VK_STRUCTURE_TYPE_DEVICE_BUFFER_MEMORY_REQUIREMENTS,
            .pNext = VK_NULL_HANDLE,
            .pCreateInfo = &bufferCreateInfo,
        };

        VkMemoryRequirements2 memoryRequirements{};
        memoryRequirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;

        vkGetDeviceBufferMemoryRequirements(mVkDevice, &query, &memoryRequirements);

        return ResourceMemoryRequirements{
            .Size = memoryRequirements.memoryRequirements.size,
            .Alignment = memoryRequirements.memoryRequirements.alignment,
            .MemoryTypeBits = memoryRequirements.memoryRequirements.memoryTypeBits,
        };
    }

    Expected<VulkanImage> VulkanContext::CreateImage(std::string_view name, const TextureDescriptor &descriptor) {
        VulkanImage image{
            .Format = ToVkFormat(descriptor.Format),
            .Extents = descriptor.Extents,
            .Mips = static_cast<u16>(descriptor.Mips),
            .Layers = static_cast<u16>(descriptor.Layers),
        };

        // Try to create the image.
        const VkImageCreateInfo imageCreateInfo = ToVkImageCreateInfo(descriptor);

        VmaAllocationCreateInfo allocationCreateInfo{};
        allocationCreateInfo.usage = VMA_MEMORY_USAGE_AUTO;

        // Only for images that a resize recreates: a GPU may allow as few as 4,096 separate allocations.
        if (HasFlag(descriptor.Usage, TextureUsage::RenderTarget | TextureUsage::DepthStencil)) {
            allocationCreateInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        }

        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(
            vmaCreateImage(mVmaAllocator, &imageCreateInfo, &allocationCreateInfo, &image.ImageHandle, &image.ImageAllocation, nullptr),
            StatusCode::FailedToCreateVulkanImage);

        SetDebugName(name, VK_OBJECT_TYPE_IMAGE, reinterpret_cast<u64>(image.ImageHandle));

        // Vulkan forbids a view of an image that is only copied.
        if (!HasFlag(descriptor.Usage, TextureUsage::Sampled | TextureUsage::Storage | TextureUsage::RenderTarget | TextureUsage::DepthStencil)) {
            return image;
        }

        // Try to create the image view.
        VkImageViewCreateInfo viewCreateInfo{};
        viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewCreateInfo.image = image.ImageHandle;
        viewCreateInfo.viewType = ToVkImageViewType(descriptor.Dimension);
        viewCreateInfo.format = image.Format;
        // Never add the stencil aspect: a shader can't read a view that has both, and drawing uses the stencil anyway.
        viewCreateInfo.subresourceRange.aspectMask = IsDepthFormat(descriptor.Format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.levelCount = descriptor.Mips;
        viewCreateInfo.subresourceRange.layerCount = descriptor.Layers;

        VkImageView imageView = VK_NULL_HANDLE;

        if (const VkResult result = vkCreateImageView(mVkDevice, &viewCreateInfo, mHostAllocator.Callbacks(), &imageView); VK_SUCCESS != result) {
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));
            DestroyImage(image);

            return std::unexpected(StatusCode::FailedToCreateVulkanImageView);
        }

        image.ImageViewHandle = imageView;

        SetDebugName(name, VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<u64>(image.ImageViewHandle));

        return image;
    }

    Expected<VulkanBuffer> VulkanContext::CreateBuffer(std::string_view name, const BufferDescriptor &descriptor) {
        VASSERT(descriptor.Size > 0 && descriptor.Usage != BufferUsage::None,
                "Invalid Vulkan Buffer Creation Size: {} or Usage: {}",
                descriptor.Size,
                std::to_underlying(descriptor.Usage));

        const VkBufferCreateInfo bufferCreateInfo = ToVkBufferCreateInfo(descriptor);
        VmaAllocationCreateInfo allocationCreateInfo{};

        switch (descriptor.Domain) {
            case MemoryDomain::DeviceLocal:
                allocationCreateInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
                break;
            case MemoryDomain::HostUpload:
                allocationCreateInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
                allocationCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                break;
            case MemoryDomain::HostReadback:
                allocationCreateInfo.usage = VMA_MEMORY_USAGE_AUTO;
                allocationCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                break;
            case MemoryDomain::DeviceUpload:
                allocationCreateInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
                allocationCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
                break;
        }

        VkBuffer buffer{ VK_NULL_HANDLE };
        VmaAllocation allocation{ VK_NULL_HANDLE };
        VmaAllocationInfo allocationInfo{};

        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vmaCreateBuffer(mVmaAllocator, &bufferCreateInfo, &allocationCreateInfo, &buffer, &allocation, &allocationInfo),
                                           StatusCode::FailedToCreateVulkanBuffer);

        VkDeviceAddress deviceAddress{ 0 };

        if (HasFlag(descriptor.Usage, BufferUsage::DeviceAddress)) {
            VkBufferDeviceAddressInfo bufferDeviceAddressInfo{
                .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                .pNext = VK_NULL_HANDLE,
                .buffer = buffer,
            };

            deviceAddress = vkGetBufferDeviceAddress(mVkDevice, &bufferDeviceAddressInfo);
        }

        SetDebugName(name, VK_OBJECT_TYPE_BUFFER, reinterpret_cast<u64>(buffer));

        return VulkanBuffer{
            .BufferHandle = buffer,
            .BufferAllocation = allocation,
            .Mapped = static_cast<std::byte *>(allocationInfo.pMappedData),
            .Address = deviceAddress,
            .Size = descriptor.Size,
        };
    }

    Expected<VulkanSampler> VulkanContext::CreateSampler(std::string_view name, const SamplerDescriptor &descriptor) {
        VkSamplerCreateInfo samplerCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .magFilter = ToVkFilter(descriptor.MagFilter),
            .minFilter = ToVkFilter(descriptor.MinFilter),
            .mipmapMode = ToVkSamplerMipmapMode(descriptor.MipmapMode),
            .addressModeU = ToVkSamplerAddressMode(descriptor.AddressU),
            .addressModeV = ToVkSamplerAddressMode(descriptor.AddressV),
            .addressModeW = ToVkSamplerAddressMode(descriptor.AddressW),
            .mipLodBias = descriptor.MipLodBias,
            .anisotropyEnable = descriptor.MaxAnisotropy > f32(1.0),
            .maxAnisotropy = std::min(descriptor.MaxAnisotropy, mCapabilities.Limits.MaxSamplerAnisotropy),
            .compareEnable = descriptor.CompareEnable,
            .compareOp = ToVkCompareOp(descriptor.CompareOp),
            .minLod = descriptor.MinLod,
            .maxLod = descriptor.MaxLod,
            .borderColor = ToVkBorderColor(descriptor.BorderColor),
            .unnormalizedCoordinates = 0,
        };

        VkSampler sampler{ VK_NULL_HANDLE };
        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkCreateSampler(mVkDevice, &samplerCreateInfo, mHostAllocator.Callbacks(), &sampler),
                                           StatusCode::FailedToCreateVulkanSampler);

        SetDebugName(name, VK_OBJECT_TYPE_SAMPLER, reinterpret_cast<u64>(sampler));

        return VulkanSampler{ .SamplerHandle = sampler };
    }

    Expected<VulkanShaderModule> VulkanContext::CreateShaderModule(std::string_view name, const ShaderBlob &blob) {
        // If:
        // - there are no shader bytes OR
        // - the total bytes is not a multiple of 4 OR
        // - there is no entry point name,
        // then return an error straight-away.
        if (0 == blob.Bytes.size() || 0 != blob.Bytes.size() % 4 || nullptr == blob.EntryPoint) {
            return std::unexpected(StatusCode::FailedToReadSpirvShader);
        }

        // Else, Let's try and create the shader module.
        const VkShaderModuleCreateInfo shaderModuleCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .codeSize = blob.Bytes.size(),
            .pCode = reinterpret_cast<const u32 *>(blob.Bytes.data()),
        };

        VkShaderModule shaderModule{ VK_NULL_HANDLE };

        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkCreateShaderModule(mVkDevice, &shaderModuleCreateInfo, mHostAllocator.Callbacks(), &shaderModule),
                                           StatusCode::FailedToCreateVulkanShaderModule);

        SetDebugName(name, VK_OBJECT_TYPE_SHADER_MODULE, reinterpret_cast<u64>(shaderModule));

        return VulkanShaderModule{ .ModuleHandle = shaderModule, .EntryPoint = blob.EntryPoint };
    }

    Expected<VulkanPipeline> VulkanContext::CreateGraphicsPipeline(std::string_view name,
                                                                   const GraphicsPipelineDescriptor &descriptor,
                                                                   const std::span<const VulkanShaderModule> shaderModules) {
        auto expectedGraphicsPipeline = mPipelineBuilder.BuildGraphicsPipeline(descriptor, shaderModules);

        if (!expectedGraphicsPipeline.has_value()) {
            return expectedGraphicsPipeline;
        }

        SetDebugName(name, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<u64>(expectedGraphicsPipeline->PipelineHandle));

        return expectedGraphicsPipeline;
    }

    Expected<VulkanPipeline>
    VulkanContext::CreateComputePipeline(std::string_view name, const ComputePipelineDescriptor &descriptor, const VulkanShaderModule &shaderModule) {
        auto expectedComputePipeline = mPipelineBuilder.BuildComputePipeline(descriptor, shaderModule);

        if (!expectedComputePipeline.has_value()) {
            return expectedComputePipeline;
        }

        SetDebugName(name, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<u64>(expectedComputePipeline->PipelineHandle));

        return expectedComputePipeline;
    }

    void VulkanContext::DestroyImage(VulkanImage image) {
        // Without a device there are only null images, and no function to destroy one with.
        if (!image.Valid()) {
            return;
        }

        vkDestroyImageView(mVkDevice, image.ImageViewHandle, mHostAllocator.Callbacks());
        vmaDestroyImage(mVmaAllocator, image.ImageHandle, image.ImageAllocation);
    }

    void VulkanContext::DestroyBuffer(VulkanBuffer buffer) {
        if (!buffer.Valid()) {
            return;
        }

        vmaDestroyBuffer(mVmaAllocator, buffer.BufferHandle, buffer.BufferAllocation);
    }

    void VulkanContext::DestroySampler(VulkanSampler sampler) {
        if (!sampler.Valid()) {
            return;
        }

        vkDestroySampler(mVkDevice, sampler.SamplerHandle, mHostAllocator.Callbacks());
    }

    void VulkanContext::DestroyShaderModule(VulkanShaderModule shaderModule) {
        if (!shaderModule.Valid()) {
            return;
        }

        vkDestroyShaderModule(mVkDevice, shaderModule.ModuleHandle, mHostAllocator.Callbacks());
    }

    void VulkanContext::DestroyPipeline(VulkanPipeline pipeline) {
        if (!pipeline.Valid()) {
            return;
        }

        vkDestroyPipeline(mVkDevice, pipeline.PipelineHandle, mHostAllocator.Callbacks());
    }

    StatusCode VulkanContext::SetDebugName(std::string_view name, VkObjectType objectType, u64 objectHandle) {
        // Null when the debug utils extension isn't available. Names are only for tools, so that isn't a failure.
        if (nullptr == vkSetDebugUtilsObjectNameEXT) {
            return StatusCode::Successful;
        }

        if (VK_NULL_HANDLE == mVkDevice || 0 == objectHandle) {
            return StatusCode::FailedToCreateVulkanObjectDebugName;
        }

        // Vulkan needs a null at the end, which a `string_view` doesn't promise, and whole UTF-8 characters, so never cut one in half.
        std::array<char, 256> terminatedName{};
        usize length = std::min(name.size(), terminatedName.size() - 1);

        while (length > 0 && length < name.size() && 0x80 == (static_cast<u8>(name[length]) & 0xC0)) {
            --length;
        }

        name.copy(terminatedName.data(), length);

        const VkDebugUtilsObjectNameInfoEXT debugObjectNameCreateInfo{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
            .pNext = VK_NULL_HANDLE,
            .objectType = static_cast<VkObjectType>(objectType),
            .objectHandle = objectHandle,
            .pObjectName = terminatedName.data(),
        };

        VE_VK_RETURN_STATUS_ON_FAILURE(vkSetDebugUtilsObjectNameEXT(mVkDevice, &debugObjectNameCreateInfo), StatusCode::FailedToCreateVulkanObjectDebugName);

        return StatusCode::Successful;
    }

    Expected<CapturedImage> VulkanContext::ReadbackImage(VulkanImage image) {
        if (!image.Valid()) {
            return std::unexpected(StatusCode::FailedToReadbackVulkanImage);
        }

        const u32 width = image.Extents.Width;
        const u32 height = image.Extents.Height;

        auto expectedPool = VulkanCommandPool::Create(this, QueueType::Graphics, 1);

        if (!expectedPool.has_value()) {
            return std::unexpected(expectedPool.error());
        }

        auto *list = expectedPool->Acquire();

        if (nullptr == list) {
            return std::unexpected(StatusCode::FailedToAllocateCommandBuffer);
        }

        BufferDescriptor bufferDescriptor{
            .Size = u64{ width } * height * sizeof(Rgba8),
            .Usage = BufferUsage::CopyDst,
            .Domain = MemoryDomain::HostReadback,
        };

        auto expectedBuffer = CreateBuffer("ReadbackBuffer", bufferDescriptor);
        if (!expectedBuffer.has_value()) {
            return std::unexpected(expectedBuffer.error());
        }

        VkBufferImageCopy region{};
        region.imageSubresource = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1 };
        region.imageExtent = { .width = width, .height = height, .depth = 1 };

        // Lets the CPU see what the copy wrote.
        VkMemoryBarrier2 toCpu{};
        toCpu.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        toCpu.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        toCpu.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toCpu.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        toCpu.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;

        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &toCpu;

        list->Begin();
        {
            vkCmdCopyImageToBuffer(list->Handle(), image.ImageHandle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, expectedBuffer->BufferHandle, 1, &region);
            vkCmdPipelineBarrier2(list->Handle(), &dependency);
        }
        list->End();

        const std::array<const VulkanCommandList *, 1> lists{ list };
        mGraphicsQueue.WaitValue(mGraphicsQueue.Submit(lists, {}, {}));

        if (DeviceLost() || VK_SUCCESS != vmaInvalidateAllocation(mVmaAllocator, expectedBuffer->BufferAllocation, 0, VK_WHOLE_SIZE)) {
            DestroyBuffer(*expectedBuffer);
            return std::unexpected(StatusCode::FailedToReadbackVulkanImage);
        }

        CapturedImage captured{ .Extents = Extent2D{ width, height }, .Pixels = std::vector<Rgba8>(usize(width) * height) };
        std::memcpy(captured.Pixels.data(), expectedBuffer->Mapped, captured.Pixels.size() * sizeof(Rgba8));
        DestroyBuffer(*expectedBuffer);

        // The image is BGRA.
        for (Rgba8 &pixel : captured.Pixels) {
            std::swap(pixel.R, pixel.B);
        }

        return captured;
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

        RendererVector<const char *> instanceExtensions{};

        if (mDeviceRequirements.RequirePresent) {
            instanceExtensions = getRequiredInstanceExtensions();
            VE_RETURN_ON_FAILURE(validateRequiredInstanceExtensions(availableExtensions, instanceExtensions));
        }

        // Carries object names in every build, and validation messages when validation is on.
        const bool hasDebugUtils = hasExtension(availableExtensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

        if (hasDebugUtils) {
            instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            VWARN("Vulkan extension {} isn't available, so GPU objects have no names and validation messages aren't shown.", VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }

        // For present fences. createLogicalDevice looks for the device's half.
        if (mDeviceRequirements.RequirePresent && hasExtension(availableExtensions, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
            mHasSurfaceMaintenanceKHR = hasExtension(availableExtensions, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
            mHasSurfaceMaintenanceEXT = hasExtension(availableExtensions, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);

            instanceExtensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
            if (mHasSurfaceMaintenanceKHR) instanceExtensions.push_back(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
            if (mHasSurfaceMaintenanceEXT) instanceExtensions.push_back(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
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
        if (nullptr == mDeviceCreationInfo.WindowHandle.NativeWindow) {
            return StatusCode::CannotCreateSurfaceWithoutWindowHandle;
        }

        auto *window = static_cast<GLFWwindow *>(mDeviceCreationInfo.WindowHandle.NativeWindow);
        VE_VK_RETURN_STATUS_ON_FAILURE(glfwCreateWindowSurface(mVkInstance, window, mHostAllocator.Callbacks(), &mVkSurface),
                                       StatusCode::FailedToCreateSurface);

        return StatusCode::Successful;
    }

    StatusCode VulkanContext::selectPhysicalDevice() {
        Expected<SelectedDevice> selected = SelectPhysicalDevice(mVkInstance, mVkSurface, mDeviceRequirements);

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

        void *featureChain = &enabledFeatures.Core;

        const std::span<const char *const> requiredExtensions = mDeviceRequirements.Extensions();
        RendererVector<const char *> enabledExtensions(requiredExtensions.begin(), requiredExtensions.end());

        // Optional, and only ever additive: a device that does not offer it still creates.
        VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT enabledPipelineLibraryFeatures{};

        if (mCapabilities.Features.GraphicsPipelineLibrary) {
            enabledExtensions.push_back(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
            enabledExtensions.push_back(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);

            enabledPipelineLibraryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT;
            enabledPipelineLibraryFeatures.pNext = featureChain;
            enabledPipelineLibraryFeatures.graphicsPipelineLibrary = VK_TRUE;
            featureChain = &enabledPipelineLibraryFeatures;
        }

        // Optional too. A device extension only works with the instance extension of its own kind.
        const bool usesKHR = mHasSurfaceMaintenanceKHR && mCapabilities.HasExtension(VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
        const bool usesEXT = mHasSurfaceMaintenanceEXT && mCapabilities.HasExtension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
        mHasPresentFences = mDeviceRequirements.RequirePresent && mCapabilities.Features.SwapchainMaintenance1 && (usesKHR || usesEXT);

        VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR enabledSwapchainMaintenanceFeatures{};

        if (mHasPresentFences) {
            enabledExtensions.push_back(usesKHR ? VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME : VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);

            enabledSwapchainMaintenanceFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR;
            enabledSwapchainMaintenanceFeatures.pNext = featureChain;
            enabledSwapchainMaintenanceFeatures.swapchainMaintenance1 = VK_TRUE;
            featureChain = &enabledSwapchainMaintenanceFeatures;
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

        VE_RETURN_ON_FAILURE(mGraphicsQueue.Initialize(this));
        VE_RETURN_ON_FAILURE(mComputeQueue.Initialize(this));
        VE_RETURN_ON_FAILURE(mTransferQueue.Initialize(this));

        return StatusCode::Successful;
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

    bool PipelineCacheValid(std::span<const std::byte> bytes, const VulkanDeviceIdentity &identity) {
        if (sizeof(VkPipelineCacheHeaderVersionOne) > bytes.size()) {
            return false;
        }

        VkPipelineCacheHeaderVersionOne header{};
        std::memcpy(&header, bytes.data(), sizeof(VkPipelineCacheHeaderVersionOne));

        return header.headerSize == sizeof(VkPipelineCacheHeaderVersionOne)                             // Make sure the header size is valid
               && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE                          // - header version is "ONE"
               && header.vendorID == identity.RawVendorID                                               // - vendorID is the same as we queried
               && header.deviceID == identity.DeviceID                                                  // - deviceID is the same as we queried
               && 0 == std::memcmp(header.pipelineCacheUUID, identity.PipelineCacheUUID, VK_UUID_SIZE); // - cache UUID is the same as we queried
    }

    void VulkanContext::createPipelineCache() {
        if (!mDeviceCreationInfo.DirectorySettings.CacheDirectory.has_value()) {
            return;
        }

        const std::filesystem::path cacheFile = *mDeviceCreationInfo.DirectorySettings.CacheDirectory / PIPELINE_CACHE_FILE_NAME.Data();
        const std::vector<std::byte> bytes = ReadBytesFromFile(cacheFile).value_or(std::vector<std::byte>{});

        VkPipelineCacheCreateInfo cacheCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = 0,
            .initialDataSize = PipelineCacheValid(bytes, mCapabilities.Identity) ? bytes.size() : 0,
            .pInitialData = bytes.data(),
        };

        const VkResult result = vkCreatePipelineCache(mVkDevice, &cacheCreateInfo, mHostAllocator.Callbacks(), &mVkPipelineCache);

        if (VK_SUCCESS == result) {
            mPipelineCacheHash = HashBuilder{}.Bytes(bytes).Finish();
            return;
        }

        VWARN("Failed to create Vulkan pipeline cache, Vulkan Result Code: {}", std::to_underlying(result));
    }

    void VulkanContext::savePipelineCache() {
        if (VK_NULL_HANDLE == mVkPipelineCache || !mDeviceCreationInfo.DirectorySettings.CacheDirectory.has_value()) {
            return;
        }

        usize size = 0;

        if (VK_SUCCESS != vkGetPipelineCacheData(mVkDevice, mVkPipelineCache, &size, nullptr)) {
            VWARN("Failed to read the Vulkan pipeline cache.");
            return;
        }

        std::vector<std::byte> cacheBytes(size);

        if (VK_SUCCESS != vkGetPipelineCacheData(mVkDevice, mVkPipelineCache, &size, cacheBytes.data())) {
            VWARN("Failed to read the Vulkan pipeline cache.");
            return;
        }

        cacheBytes.resize(size);

        if (HashBuilder{}.Bytes(cacheBytes).Finish() == mPipelineCacheHash) {
            return;
        }

        const std::filesystem::path &directory = *mDeviceCreationInfo.DirectorySettings.CacheDirectory;

        // Written under its own name and then renamed, so that the cache file is always complete, even if two copies of the app close at once.
        const std::filesystem::path tempFile = directory / std::format("{}.{}.tmp", PIPELINE_CACHE_FILE_NAME, UUID{}.GetUUID());

        // The overloads that take an error code: this runs in the destructor, where an exception would end the program.
        std::error_code error{};
        std::filesystem::create_directories(directory, error);

        std::ofstream file(tempFile, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char *>(cacheBytes.data()), static_cast<std::streamsize>(cacheBytes.size()));

        // The last bytes are only written here, so check for failure afterwards.
        file.close();

        if (!file.fail()) {
            std::filesystem::rename(tempFile, directory / PIPELINE_CACHE_FILE_NAME.Data(), error);
        }

        if (file.fail() || error) {
            VWARN("Failed to save the Vulkan pipeline cache in {}", directory.string());
            std::filesystem::remove(tempFile, error);
        }
    }

    StatusCode VulkanContext::createGraphicsPipeline() {
        // One file with both entry points.
        const std::optional<std::vector<std::byte>> shaderBytes = ReadBytesFromFile("assets/shaders/triangle.spv");

        if (!shaderBytes.has_value()) {
            VFATAL("Failed to read critical shader files. The application cannot start.");
            return StatusCode::FailedToReadSpirvShader;
        }

        // Try to create the vertex shader module.
        const ShaderBlob vertexShaderBlob{
            .Bytes = *shaderBytes,
            .Stage = ShaderStage::Vertex,
            .EntryPoint = "vertexMain",
        };

        const auto expectedVertexShaderModule = CreateShaderModule("TriangleVertexShaderModule", vertexShaderBlob);

        if (!expectedVertexShaderModule.has_value()) {
            return expectedVertexShaderModule.error();
        }

        // Try to create fragment shader module.
        const ShaderBlob fragmentShaderBlob{
            .Bytes = *shaderBytes,
            .Stage = ShaderStage::Fragment,
            .EntryPoint = "fragmentMain",
        };

        const auto expectedFragmentShaderModule = CreateShaderModule("TriangleFragmentShaderModule", fragmentShaderBlob);

        if (!expectedFragmentShaderModule.has_value()) {
            // Destroy the vertex shader module if we failed to create the fragment shader module.
            DestroyShaderModule(*expectedVertexShaderModule);

            return expectedFragmentShaderModule.error();
        }

        mVertexShaderModule = *expectedVertexShaderModule;
        mFragmentShaderModule = *expectedFragmentShaderModule;

        const ShaderKey vKey{ .SourceHash = 1, .ShaderStage = ShaderStage::Vertex, .ShaderTarget = ShaderTarget::SpirV };
        const ShaderKey fKey{ .SourceHash = 1, .ShaderStage = ShaderStage::Fragment, .ShaderTarget = ShaderTarget::SpirV };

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
                .DepthTest = true,
                .DepthWrite = true,
                .DepthCompare = CompareOp::GreaterEqual,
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
        };

        const std::array<VulkanShaderModule, 2> shaderStages{
            *expectedVertexShaderModule,
            *expectedFragmentShaderModule,
        };
        const auto expectedPipeline = CreateGraphicsPipeline("TriangleGraphicsPipeline", pipelineDescriptor, shaderStages);

        if (!expectedPipeline.has_value()) {
            VWARN("Failed to create graphics pipeline.");
            return expectedPipeline.error();
        }

        mGraphicsPipeline = *expectedPipeline;

        return StatusCode::Successful;
    }

    void VulkanContext::destroySurface() {
        if (VK_NULL_HANDLE != mVkInstance && VK_NULL_HANDLE != mVkSurface) {
            vkDestroySurfaceKHR(mVkInstance, mVkSurface, mHostAllocator.Callbacks());

            mVkSurface = VK_NULL_HANDLE;
        }
    }

} // namespace Vulkyrie
