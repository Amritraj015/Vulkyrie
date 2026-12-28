module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_context;

import std;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.static_string;
import vulkyrie.core.utilities.hash_builder;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.captured_image;

import :internal.vulkan_descriptor_heap;
import :internal.vulkan_host_allocator;
import :internal.vulkan_types;
import :internal.vulkan_command_list;
import :internal.vulkan_pipeline_builder;
import :internal.vulkan_queue;
import :internal.vulkan_swapchain;

namespace Vulkyrie {

    /** @brief Checks that a saved pipeline cache was made by this GPU and driver. Only its header is checked, not the data after it.
     * @param bytes The whole file. May be empty.
     * @param identity The GPU to compare the header with.
     * @returns Whether the driver can be given the file. */
    [[nodiscard]] bool PipelineCacheValid(std::span<const std::byte> bytes, const VulkanDeviceIdentity &identity);

    /** @brief The Vulkan instance, the GPU and its queues. Creates and destroys GPU objects, and knows nothing about frames. */
    class VulkanContext final {
    public:
        /** @brief Stores the settings. Nothing reaches the driver before `Initialize`.
         * @param info The settings. The window must outlive the context. */
        explicit VulkanContext(const DeviceCreationInfo &info);

        VE_DELETE_MOVE_AND_COPY(VulkanContext);

        /** @brief Waits for the GPU to finish, then destroys the device, the surface and the instance. Anything made with them must be gone
         * by then. */
        ~VulkanContext();

        /** @brief Returns whether `Initialize` succeeded. */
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

        /** @brief Returns what the selected GPU supports, in terms that suit any graphics API. */
        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const {
            return mCapabilities.ToDeviceCapabilities();
        }

        /** @brief Returns what the selected GPU supports, in Vulkan's terms. */
        [[nodiscard]] VE_INLINE const VulkanDeviceCapabilities &GetVulkanDeviceCapabilities() const noexcept {
            return mCapabilities;
        }

        /** @brief Returns the device, null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkDevice Device() const noexcept {
            return mVkDevice;
        }

        /** @brief Returns the selected GPU, null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkPhysicalDevice PhysicalDevice() const noexcept {
            return mVkPhysicalDevice;
        }

        /** @brief Returns the window's surface. Always null if headless. */
        [[nodiscard]] VE_INLINE VkSurfaceKHR Surface() const noexcept {
            return mVkSurface;
        }

        /** @brief Returns the descriptor heap, which is empty so far. */
        [[nodiscard]] VE_INLINE VulkanDescriptorHeap Heap() const noexcept {
            return mHeap;
        }

        /** @brief Returns the driver's pipeline cache. Null if there's no cache folder or it couldn't be created. */
        [[nodiscard]] VE_INLINE VkPipelineCache PipelineCache() const noexcept {
            return mVkPipelineCache;
        }

        /** @brief Returns the allocator for the driver's own CPU memory. An object created with its `Callbacks()` must be destroyed
         * with them too. */
        [[nodiscard]] VE_INLINE VulkanHostAllocator &HostAllocator() noexcept {
            return mHostAllocator;
        }

        /** @brief Creates the instance, the surface unless headless, the device, its queues and the triangle's pipeline. Call it once.
         * @returns `Successful`, or the status code of the first step that failed. */
        StatusCode Initialize();

        /** @brief Creates an image, its memory, and one view of all its mips and layers.
         *
         * An image that is only copied to or from has no view, because Vulkan doesn't allow one.
         * @param name The debug name for the image.
         * @param descriptor The image to create. `Layers` must suit `Dimension`, and a cube map's width and height must be equal.
         * @returns The image, which `DestroyImage` must destroy, or the status code of the step that failed. */
        [[nodiscard]] Expected<VulkanImage> CreateImage(std::string_view name, const TextureDescriptor &descriptor);

        /** @brief Creates a buffer and its memory. `Mapped` is null for `MemoryDomain::DeviceLocal`, and never null for the other domains.
         * @param name The debug name for the buffer.
         * @param descriptor The buffer to create. It needs a size and at least one usage.
         * @returns The buffer, which `DestroyBuffer` must destroy, or `FailedToCreateVulkanBuffer`. */
        [[nodiscard]] Expected<VulkanBuffer> CreateBuffer(std::string_view name, const BufferDescriptor &descriptor);

        /** @brief Creates a sampler.
         * @param name The debug name for the sampler.
         * @param descriptor The sampler to create. `MaxAnisotropy` is lowered to what the GPU allows.
         * @returns The sampler, which `DestroySampler` must destroy, or `FailedToCreateVulkanSampler`. */
        [[nodiscard]] Expected<VulkanSampler> CreateSampler(std::string_view name, const SamplerDescriptor &descriptor);

        /** @brief Creates a shader module.
         * @param name The debug name for the shader module.
         * @param blob The compiled shader. Its entry point name isn't copied, so it must outlive the module.
         * @returns The module, which `DestroyShaderModule` must destroy, `FailedToReadSpirvShader` for a blob without a name or whose size
         * can't be a shader's, or `FailedToCreateVulkanShaderModule`. */
        [[nodiscard]] Expected<VulkanShaderModule> CreateShaderModule(std::string_view name, const ShaderBlob &blob);

        /** @brief Creates a pipeline that draws.
         * @param name The debug name for the graphics pipeline.
         * @param descriptor The pipeline to create.
         * @param shaderModules One module for each shader key that `descriptor` sets, in the order it declares them.
         * @returns The pipeline, which `DestroyPipeline` must destroy, `FailedToCreateVulkanGraphicsPipeline`, or the status code of a layout
         * that couldn't be created. */
        [[nodiscard]] Expected<VulkanPipeline>
        CreateGraphicsPipeline(std::string_view name, const GraphicsPipelineDescriptor &descriptor, const std::span<const VulkanShaderModule> shaderModules);

        /** @brief Creates a pipeline that computes.
         * @param name The debug name for the compute pipeline.
         * @param descriptor The pipeline to create.
         * @param shaderModule The module of its compute shader.
         * @returns The pipeline, which `DestroyPipeline` must destroy, `FailedToCreateVulkanComputePipeline`, or the status code of a layout
         * that couldn't be created. */
        [[nodiscard]] Expected<VulkanPipeline>
        CreateComputePipeline(std::string_view name, const ComputePipelineDescriptor &descriptor, const VulkanShaderModule &shaderModule);

        /** @brief Destroys an image, its view and its memory at once, so the GPU must be finished with it.
         * @param image An image from `CreateImage`, never one of the swapchain's. A null image is ignored. */
        void DestroyImage(VulkanImage image);

        /** @brief Destroys a buffer and its memory at once, so the GPU must be finished with it.
         * @param buffer A buffer from `CreateBuffer`. A null buffer is ignored. */
        void DestroyBuffer(VulkanBuffer buffer);

        /** @brief Destroys a sampler at once, so the GPU must be finished with it.
         * @param sampler A sampler from `CreateSampler`. A null sampler is ignored. */
        void DestroySampler(VulkanSampler sampler);

        /** @brief Destroys a shader module. Pipelines made from it still work.
         * @param shaderModule A module from `CreateShaderModule`. A null module is ignored. */
        void DestroyShaderModule(VulkanShaderModule shaderModule);

        /** @brief Destroys a pipeline at once, so the GPU must be finished with it.
         * @param pipeline A pipeline from `CreateGraphicsPipeline` or `CreateComputePipeline`. A null pipeline is ignored. */
        void DestroyPipeline(VulkanPipeline pipeline);

        /** @brief Returns what an image of this shape costs, straight from the driver.
         *
         * `vkGetDeviceImageMemoryRequirements` (Vulkan 1.3 / VK_KHR_maintenance4) answers this from a
         * `VkImageCreateInfo` without creating an image, which is what makes it usable while the frame graph is
         * still planning. It is also the only sound source: tiling, mip-tail packing and alignment are the
         * driver's, and a packer fed a CPU-side guess places resources overlapping.
         * @param descriptor The descriptor to size.
         * @returns The size, the alignment and the memory types that an image from `CreateImage` needs. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const;

        /** @brief Returns what a buffer of this shape costs, via `vkGetDeviceBufferMemoryRequirements`.
         * @param descriptor The descriptor to size. It needs a size and at least one usage.
         * @returns The size, the alignment and the memory types that a buffer from `CreateBuffer` needs. */
        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const;

        /** @brief Blocks until the GPU has finished all its work. Uses every queue, so only call it from the thread that created them. */
        void WaitIdle() const;

        /** @brief Replaces the window's surface. The old one's swapchain must be destroyed first. Never call it if headless.
         * @returns `Successful`, or `FailedToCreateSurface`, which leaves no surface. */
        [[nodiscard]] StatusCode RecreateSurface();

        /** @brief Returns whether a present can signal a fence once its semaphore and its swapchain may be destroyed. */
        [[nodiscard]] VE_INLINE bool HasPresentFences() const noexcept {
            return mHasPresentFences;
        }

        /** @brief Names a GPU object for tools such as RenderDoc and for validation messages, whether or not validation is on.
         *
         * The driver allocates a copy of the name, so call it when creating the object, not every frame.
         * @param name The name to show, in UTF-8. Only its first 255 bytes are kept.
         * @param objectType What `objectHandle` is.
         * @param objectHandle The object, cast to an integer.
         * @returns `Successful`, also if this machine can't store names. If it can, `FailedToCreateVulkanObjectDebugName` without a
         * device or an object, or if the driver fails. */
        StatusCode SetDebugName(std::string_view name, VkObjectType objectType, u64 objectHandle);

        // -----------------------------------------------------------------------------------------------
        // TODO: The following methods are temporary, only meant for testing, remove them once done.
        /** @brief Returns the triangle's pipeline. Only for `RecordTriangle`. */
        [[nodiscard]] VE_INLINE VkPipeline GetGraphicsPipeline() const noexcept {
            return mGraphicsPipeline.PipelineHandle;
        }

        /** @brief Copies an image to the CPU, and waits for the graphics queue. Submits, so only call it from the thread that created the
         * queues.
         * @param image A BGRA8 image created with `TextureUsage::CopySrc`, in the layout for copying from it.
         * @returns The picture, `FailedToCreateCommandPool`, `FailedToAllocateCommandBuffer`, `FailedToCreateVulkanBuffer`, or
         * `FailedToReadbackVulkanImage` if the image is null or the copy failed. */
        [[nodiscard]] Expected<CapturedImage> ReadbackImage(VulkanImage image);
        // -----------------------------------------------------------------------------------------------

    private:
        /** @brief Counts the driver's own CPU memory. Declared first, so that it outlives everything created with it. */
        VulkanHostAllocator mHostAllocator{};

        /** @brief What the selected GPU supports. */
        VulkanDeviceCapabilities mCapabilities{};

        /** @brief What the context was created with. */
        DeviceCreationInfo mDeviceCreationInfo;

        /** @brief What a GPU must support to be selected. */
        DeviceRequirements mDeviceRequirements{};

        /** @brief What the validation layer checks. */
        ValidationConfig mValidationConfig{};

        /** @brief How many errors the validation layer has reported. Atomic because the layer reports from whichever thread made the call. */
        std::atomic<u32> mValidationErrorCount{ 0 };

        /** @brief Vulkan itself, before any GPU is chosen. */
        VkInstance mVkInstance{ VK_NULL_HANDLE };

        /** @brief Passes validation messages to the log. Null without validation. */
        VkDebugUtilsMessengerEXT mVkDebugMessenger{ VK_NULL_HANDLE };

        /** @brief The window's surface. Null if headless. */
        VkSurfaceKHR mVkSurface{ VK_NULL_HANDLE };

        /** @brief The selected GPU. */
        VkPhysicalDevice mVkPhysicalDevice{ VK_NULL_HANDLE };

        /** @brief The connection to the selected GPU. */
        VkDevice mVkDevice{ VK_NULL_HANDLE };

        /** @brief Draws and presents. */
        VulkanQueue mGraphicsQueue{ QueueType::Graphics };

        /** @brief Runs compute work. */
        VulkanQueue mComputeQueue{ QueueType::Compute };

        /** @brief Copies. */
        VulkanQueue mTransferQueue{ QueueType::Transfer };

        /** @brief Hands out GPU memory. */
        VmaAllocator mVmaAllocator{ VK_NULL_HANDLE };

        // ------------------------------------
        // TODO: May need to remove these from here.
        /** @brief Builds the triangle's pipeline. */
        VulkanPipelineBuilder mPipelineBuilder{ this };

        // TODO: Shader modules.
        /** @brief Empty so far. */
        VulkanDescriptorHeap mHeap{};

        /** @brief The triangle's shaders and pipeline. */
        VulkanShaderModule mVertexShaderModule{};
        VulkanShaderModule mFragmentShaderModule{};
        VulkanPipeline mGraphicsPipeline{};

        /** @brief The driver's pipeline cache. Null if there's no cache folder or it couldn't be created. */
        VkPipelineCache mVkPipelineCache{ VK_NULL_HANDLE };

        /** @brief The hash of the file the pipeline cache was loaded from, so that an unchanged cache isn't written again. */
        HashBuilder::Hash mPipelineCacheHash{ 0 };

        /** @brief Whether `Initialize` succeeded. */
        bool mContextCreated{ false };

        /** @brief Whether the instance has `VK_KHR_surface_maintenance1`, which the KHR device extension for present fences needs. */
        bool mHasSurfaceMaintenanceKHR{ false };

        /** @brief The same for `VK_EXT_surface_maintenance1` and the EXT device extension. */
        bool mHasSurfaceMaintenanceEXT{ false };

        /** @brief Whether the device was created with either extension for present fences. */
        bool mHasPresentFences{ false };

        /** @brief Whether rendering must stop, for good. Atomic because every thread that records commands can fail. */
        std::atomic<bool> mDeviceLost{ false };

        // The steps of `Initialize`, in order. Each needs the ones before it, and returns `Successful` or why it failed.
        /** @brief Loads Vulkan and creates the instance, with the validation layer if it's wanted and installed. */
        StatusCode createInstance();

        /** @brief Creates the window's surface. Fails without a window, so a headless context skips it. */
        StatusCode createSurface();

        /** @brief Selects the best GPU that meets `mDeviceRequirements`. */
        StatusCode selectPhysicalDevice();

        /** @brief Creates the device and its queues. */
        StatusCode createLogicalDevice();

        /** @brief Creates `mVmaAllocator`. */
        StatusCode initializeVulkanMemoryAllocator();

        /** @brief Creates `mVkPipelineCache` from the file in the cache folder, or empty if that file is missing or was made for another GPU
         * or driver. Never stops startup. */
        void createPipelineCache();

        /** @brief Writes `mVkPipelineCache` to the cache folder, if it differs from the file it was loaded from. */
        void savePipelineCache();

        /** @brief Creates the triangle's shaders and pipeline, from a file in the working directory. */
        StatusCode createGraphicsPipeline();

        /** @brief Destroys the surface, if there is one. Its swapchain must be destroyed first. */
        void destroySurface();
    };

} // namespace Vulkyrie
