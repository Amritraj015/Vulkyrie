module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_context;

import std;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import :internal.vulkan_descriptor_heap;
import :internal.vulkan_host_allocator;
import :internal.vulkan_types;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.static_string;

import :internal.vulkan_command_list;
import :internal.vulkan_pipeline_builder;
import :internal.vulkan_queue;
import :internal.vulkan_swapchain;

namespace Vulkyrie {

    class VulkanContext final {
    public:
        explicit VulkanContext(const DeviceCreationInfo &info);

        VE_DELETE_MOVE_AND_COPY(VulkanContext);

        ~VulkanContext();

        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return mContextCreated;
        }

        /** @brief Returns the queue that draws and presents. */
        [[nodiscard]] VE_INLINE VulkanQueue &GraphicsQueue() noexcept {
            return mGraphicsQueue;
        }

        /** @brief Returns the queue for copies. */
        [[nodiscard]] VE_INLINE VulkanQueue &TransferQueue() noexcept {
            return mTransferQueue;
        }

        /** @brief Returns the queue for compute work. */
        [[nodiscard]] VE_INLINE VulkanQueue &ComputeQueue() noexcept {
            return mComputeQueue;
        }

        /** @brief Returns whether rendering must stop, for good. True after any failed submit, wait or recording, not only when the GPU is lost. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            return mDeviceLost.load(std::memory_order_relaxed);
        }

        /** @brief Stops rendering for good. Return a recoverable error to the caller instead of calling this. Any thread may call it. */
        VE_INLINE void MarkDeviceLost() noexcept {
            mDeviceLost.store(true, std::memory_order_relaxed);
        }

        /** @brief Returns how many errors the validation layer has reported. Always 0 without the layer. */
        [[nodiscard]] VE_INLINE u32 ValidationErrorCount() const noexcept {
            return mValidationErrorCount.load(std::memory_order_relaxed);
        }

        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const {
            return mCapabilities.ToDeviceCapabilities();
        }

        [[nodiscard]] VE_INLINE const VulkanDeviceCapabilities &GetVulkanDeviceCapabilities() const noexcept {
            return mCapabilities;
        }

        [[nodiscard]] VE_INLINE VkDevice Device() const noexcept {
            return mVkDevice;
        }

        [[nodiscard]] VE_INLINE VkPhysicalDevice PhysicalDevice() const noexcept {
            return mVkPhysicalDevice;
        }

        [[nodiscard]] VE_INLINE VkSurfaceKHR Surface() const noexcept {
            return mVkSurface;
        }

        [[nodiscard]] VE_INLINE VulkanDescriptorHeap Heap() const noexcept {
            return mHeap;
        }

        [[nodiscard]] VE_INLINE VkPipelineCache PipelineCache() const noexcept {
            return mVkPipelineCache;
        }

        /** @brief Returns the allocator for the driver's own CPU memory. An object created with its `Callbacks()` must be destroyed
         * with them too. */
        [[nodiscard]] VE_INLINE VulkanHostAllocator &HostAllocator() noexcept {
            return mHostAllocator;
        }

        StatusCode Initialize();

        /** @brief Creates an image, its memory, and one view of all its mips and layers.
         *
         * An image that is only copied to or from has no view, because Vulkan doesn't allow one.
         * @param descriptor The image to create. `Layers` must suit `Dimension`, and a cube map's width and height must be equal.
         * @returns The image, which `DestroyImage` must destroy, or the status code of the step that failed. */
        [[nodiscard]] std::expected<VulkanImage, StatusCode> CreateImage(const TextureDescriptor &descriptor);
        [[nodiscard]] std::expected<VulkanBuffer, StatusCode> CreateBuffer(const BufferDescriptor &descriptor);
        [[nodiscard]] std::expected<VulkanSampler, StatusCode> CreateSampler(const SamplerDescriptor &descriptor);
        [[nodiscard]] std::expected<VulkanShaderModule, StatusCode> CreateShaderModule(const ShaderBlob &blob);
        [[nodiscard]] std::expected<VulkanPipeline, StatusCode> CreateGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor);
        [[nodiscard]] std::expected<VulkanPipeline, StatusCode> CreateComputePipeline(const ComputePipelineDescriptor &descriptor);

        /** @brief Destroys an image, its view and its memory at once, so the GPU must be finished with it.
         * @param image An image from `CreateImage`, never one of the swapchain's. A null image is ignored. */
        void DestroyImage(VulkanImage image);
        void DestroyBuffer(VulkanBuffer buffer);
        void DestroySampler(VulkanSampler sampler);
        void DestroyShaderModule(VulkanShaderModule shaderModule);
        void DestroyPipeline(VulkanPipeline pipeline);

        /** @brief Returns what an image of this shape costs, straight from the driver.
         *
         * `vkGetDeviceImageMemoryRequirements` (Vulkan 1.3 / VK_KHR_maintenance4) answers this from a
         * `VkImageCreateInfo` without creating an image, which is what makes it usable while the frame graph is
         * still planning. It is also the only sound source: tiling, mip-tail packing and alignment are the
         * driver's, and a packer fed a CPU-side guess places resources overlapping.
         * @param descriptor The descriptor to size. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const;

        /** @brief Returns what a buffer of this shape costs, via `vkGetDeviceBufferMemoryRequirements`.
         * @param descriptor The descriptor to size. */
        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const;

        /** @brief Blocks until the GPU has finished all its work. Uses every queue, so only call it from the thread that created them. */
        void WaitIdle() const;

        /** @brief Replaces the window's surface. The old one's swapchain must be destroyed first.
         * @returns `Successful`, or `FailedToCreateSurface`, which leaves no surface. */
        [[nodiscard]] StatusCode RecreateSurface();

        /** @brief Returns whether a present can signal a fence once its semaphore and its swapchain may be destroyed. */
        [[nodiscard]] VE_INLINE bool HasPresentFences() const noexcept {
            return mHasPresentFences;
        }

        /** @brief Names a GPU object for tools such as RenderDoc and for validation messages, whether or not validation is on.
         *
         * The driver allocates a copy of the name, so call it when creating the object, not every frame.
         * @param name The name to show.
         * @param objectType What `objectHandle` is.
         * @param objectHandle The object, cast to an integer.
         * @returns `FailedToCreateVulkanObjectDebugName` without a device or an object, or if the driver fails. `Successful`
         * otherwise, even if this machine can't store names. */
        StatusCode SetDebugName(StaticString name, VkObjectType objectType, u64 objectHandle);

        // TODO: remove this.
        /** @brief Returns the triangle's pipeline. Only for `RecordTriangle`. */
        [[nodiscard]] VE_INLINE VkPipeline GetGraphicsPipeline() const noexcept {
            return mVkGraphicsPipeline;
        }

    private:
        VulkanHostAllocator mHostAllocator{};
        VulkanDeviceCapabilities mCapabilities{};
        DeviceCreationInfo mDeviceCreationInfo;
        DeviceRequirements mDeviceRequirements{};
        ValidationConfig mValidationConfig{};

        /** @brief Atomic because the layer reports from whichever thread made the call. */
        std::atomic<u32> mValidationErrorCount{ 0 };

        VkInstance mVkInstance{ VK_NULL_HANDLE };
        VkDebugUtilsMessengerEXT mVkDebugMessenger{ VK_NULL_HANDLE };
        VkSurfaceKHR mVkSurface{ VK_NULL_HANDLE };
        VkPhysicalDevice mVkPhysicalDevice{ VK_NULL_HANDLE };
        VkDevice mVkDevice{ VK_NULL_HANDLE };

        VulkanQueue mGraphicsQueue{ QueueType::Graphics };
        VulkanQueue mComputeQueue{ QueueType::Compute };
        VulkanQueue mTransferQueue{ QueueType::Transfer };

        VmaAllocator mVmaAllocator{ VK_NULL_HANDLE };

        // ------------------------------------
        // TODO: May need to remove these from here.
        VulkanPipelineBuilder mPipelineBuilder{ this };

        // TODO: Shader modules.
        VulkanDescriptorHeap mHeap{};
        VkShaderModule mVkVertexShaderModule{ VK_NULL_HANDLE };
        VkShaderModule mVkFragmentShaderModule{ VK_NULL_HANDLE };
        VkPipeline mVkGraphicsPipeline{ VK_NULL_HANDLE };
        VkPipelineCache mVkPipelineCache{ VK_NULL_HANDLE };

        bool mContextCreated{ false };

        /** @brief Whether the instance has `VK_KHR_surface_maintenance1`, which the KHR device extension for present fences needs. */
        bool mHasSurfaceMaintenanceKHR{ false };

        /** @brief The same for `VK_EXT_surface_maintenance1` and the EXT device extension. */
        bool mHasSurfaceMaintenanceEXT{ false };

        /** @brief Whether the device was created with either extension for present fences. */
        bool mHasPresentFences{ false };

        /** @brief Atomic because every thread that records commands can fail. */
        std::atomic<bool> mDeviceLost{ false };

        StatusCode createInstance();
        StatusCode createSurface();
        StatusCode selectPhysicalDevice();
        StatusCode createLogicalDevice();
        StatusCode initializeVulkanMemoryAllocator();
        StatusCode createGraphicsPipeline();

        /** @brief Destroys the surface, if there is one. Its swapchain must be destroyed first. */
        void destroySurface();
    };

} // namespace Vulkyrie
