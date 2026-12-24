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

    struct FrameResources {
        VkCommandPool CommandPool = VK_NULL_HANDLE;
        VkCommandBuffer CommandBuffer = VK_NULL_HANDLE;
        // VkSemaphore ImageAcquiredSemaphore = VK_NULL_HANDLE;
    };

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

        /** @brief Returns whether rendering must stop. True after any failure, not only `DeviceStatus::Lost`. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            switch (mStatus) {
                case DeviceStatus::Lost:
                case DeviceStatus::OutOfDeviceMemory:
                case DeviceStatus::OutOfHostMemory:
                case DeviceStatus::ValidationFailed:
                case DeviceStatus::Unknown:
                    return true;
                default:
                    return false;
            }
        }

        /** @brief Returns the device's status. Once `DeviceLost` is true, this is the first failure. */
        [[nodiscard]] VE_INLINE DeviceStatus GetDeviceStatus() const noexcept {
            return mStatus;
        }

        /** @brief Records the device's status. The first failure sticks, because later ones follow from it.
         * @param status The new status. Return a recoverable error to the caller instead of recording it here. */
        VE_INLINE void SetDeviceStatus(DeviceStatus status) noexcept {
            if (!DeviceLost()) {
                mStatus = status;
            }
        }

        /** @brief Records `DeviceStatus::Lost`. */
        VE_INLINE void MarkDeviceLost() noexcept {
            SetDeviceStatus(DeviceStatus::Lost);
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

        StatusCode Initialize();

        [[nodiscard]] VulkanImage CreateImage(const TextureDescriptor &descriptor);
        [[nodiscard]] VulkanBuffer CreateBuffer(const BufferDescriptor &descriptor);
        [[nodiscard]] VulkanSampler CreateSampler(const SamplerDescriptor &descriptor);
        [[nodiscard]] VulkanShaderModule CreateShaderModule(const ShaderBlob &blob);
        [[nodiscard]] VulkanPipeline CreateGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor);
        [[nodiscard]] VulkanPipeline CreateComputePipeline(const ComputePipelineDescriptor &descriptor);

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
        void test();

    private:
        constexpr static VkFormat DEPTH_FORMAT{ VK_FORMAT_D32_SFLOAT };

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

        VulkanQueue mGraphicsQueue{};
        VulkanQueue mComputeQueue{};
        VulkanQueue mTransferQueue{};

        VmaAllocator mVmaAllocator{ VK_NULL_HANDLE };

        // ------------------------------------
        // TODO: May need to remove these from here.
        VulkanSwapchain mSwapchain{};
        VulkanPipelineBuilder mPipelineBuilder{ this, &mHostAllocator };

        // ------------------------------------
        // TODO: Move to VulkanSwapchain class.
        VkImage mVkDepthImage{ VK_NULL_HANDLE };
        VkImageView mVkDepthImageView{ VK_NULL_HANDLE };
        VmaAllocation mVmaDepthImageAllocation{ VK_NULL_HANDLE };

        // TODO: Shader modules.
        VulkanDescriptorHeap mHeap{};
        VkShaderModule mVkVertexShaderModule{ VK_NULL_HANDLE };
        VkShaderModule mVkFragmentShaderModule{ VK_NULL_HANDLE };
        VkPipeline mVkGraphicsPipeline{ VK_NULL_HANDLE };
        VkPipelineCache mVkPipelineCache{ VK_NULL_HANDLE };
        std::array<FrameResources, 2> mFrameResources{}; // TODO: Change the size of this array to Backend::kFramesInFlight

        u64 frameIndex{ 0 };
        u32 MaxFramesInFlight{ 2 };
        u32 nextSignalValue{ MaxFramesInFlight + 1 };
        // bool requireSwapchainRecreate{ false };
        // ------------------------------------

        bool mContextCreated{ false };
        DeviceStatus mStatus{ DeviceStatus::Uninitialized };

        StatusCode createInstance();
        StatusCode createSurface();
        StatusCode selectPhysicalDevice();
        StatusCode createLogicalDevice();
        StatusCode initializeVulkanMemoryAllocator();
        StatusCode createSwapchain();
        StatusCode createGraphicsPipeline();
        StatusCode createSynchronizationResources();
        StatusCode createCommandBuffers();

        void destroySwapchain();
    };

} // namespace Vulkyrie
