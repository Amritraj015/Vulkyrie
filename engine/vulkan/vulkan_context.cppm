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

    /** @brief Checks whether a saved pipeline cache was created by this GPU and driver. This only checks the header and
     * not the data after it.
     * @param bytes The contents of the file, which may be empty.
     * @param identity The GPU to compare the header with.
     * @returns Whether the file can be passed to the driver. */
    [[nodiscard]] bool PipelineCacheValid(std::span<const std::byte> bytes, const VulkanDeviceIdentity &identity);

    /** @brief The Vulkan instance, the GPU and its queues. It creates and destroys GPU objects, and knows nothing about
     * frames. */
    class VulkanContext final {
    public:
        /** @brief Stores the settings. The driver isn't used before `Initialize`.
         * @param info The settings. The window must outlive the context. */
        explicit VulkanContext(const DeviceCreationInfo &info);

        VE_DELETE_MOVE_AND_COPY(VulkanContext);

        /** @brief Waits for the GPU to finish, then destroys the device, the surface and the instance. Everything that
         * was created with them must already be destroyed. */
        ~VulkanContext();

        /** @brief Returns whether `Initialize` has succeeded. */
        [[nodiscard]] VE_INLINE bool ContextCreated() const noexcept {
            return mContextCreated;
        }

        /** @brief Returns the queue for drawing and presenting. */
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

        /** @brief Returns whether rendering must stop for good. This is true after any submit, wait or recording has
         * failed, and not only if the GPU was lost. */
        [[nodiscard]] VE_INLINE bool DeviceLost() const noexcept {
            return mDeviceLost.load(std::memory_order_relaxed);
        }

        /** @brief Stops rendering for good. If an error can be recovered from, return it to the caller instead. Any
         * thread may call this. */
        VE_INLINE void MarkDeviceLost() noexcept {
            mDeviceLost.store(true, std::memory_order_relaxed);
        }

        /** @brief Returns how many errors the validation layer has reported. It is always 0 without the layer. */
        [[nodiscard]] VE_INLINE u32 ValidationErrorCount() const noexcept {
            return mValidationErrorCount.load(std::memory_order_relaxed);
        }

        /** @brief Returns what the selected GPU supports, independent of the graphics API. */
        [[nodiscard]] VE_INLINE const DeviceCapabilities &QueryCapabilities() const {
            return mCapabilities.ToDeviceCapabilities();
        }

        /** @brief Returns what the selected GPU supports, with everything that is specific to Vulkan. */
        [[nodiscard]] VE_INLINE const VulkanDeviceCapabilities &GetVulkanDeviceCapabilities() const noexcept {
            return mCapabilities;
        }

        /** @brief Returns the device. It is null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkDevice Device() const noexcept {
            return mVkDevice;
        }

        /** @brief Returns the selected GPU. It is null before `Initialize`. */
        [[nodiscard]] VE_INLINE VkPhysicalDevice PhysicalDevice() const noexcept {
            return mVkPhysicalDevice;
        }

        /** @brief Returns the surface of the window. It is always null if the renderer is headless. */
        [[nodiscard]] VE_INLINE VkSurfaceKHR Surface() const noexcept {
            return mVkSurface;
        }

        /** @brief Returns the descriptor heap, through which shaders access textures and samplers. */
        [[nodiscard]] VE_INLINE VulkanDescriptorHeap &Heap() noexcept {
            return mHeap;
        }

        /** @brief Returns the driver's pipeline cache. It is null if there is no cache folder, or if the cache couldn't
         * be created. */
        [[nodiscard]] VE_INLINE VkPipelineCache PipelineCache() const noexcept {
            return mVkPipelineCache;
        }

        /** @brief Returns the allocator for the CPU memory of the driver. An object that was created with its
         * `Callbacks()` must also be destroyed with them. */
        [[nodiscard]] VE_INLINE VulkanHostAllocator &HostAllocator() noexcept {
            return mHostAllocator;
        }

        /** @brief Creates the instance, the surface if there is a window, the device, its queues and the driver's
         * pipeline cache. Call it once.
         * @returns `Successful`, or the status code of the first step that failed. */
        StatusCode Initialize();

        /** @brief Creates an image, its memory, and one view of all its mips and layers. Shaders can then access it
         * through the descriptor heap. Only call this from the thread that called `Initialize`.
         *
         * An image that is only copied to or from has no view, because Vulkan doesn't allow one. If the heap has no free
         * slot, shaders sample the fallback instead of the image.
         * @param name The debug name for the image.
         * @param descriptor The image to create. `Layers` must fit `Dimension`, and the width and height of a cube map
         * must be equal.
         * @returns The image, which must be destroyed with `DestroyImage`, or the status code of the step that failed.
         * That is `DescriptorHeapFull` if the heap has no free slot for a texture that shaders write. */
        [[nodiscard]] Expected<VulkanImage> CreateImage(std::string_view name, const TextureDescriptor &descriptor);

        /** @brief Creates a buffer and its memory. `Mapped` is null for `MemoryDomain::DeviceLocal`, and never null for
         * the other domains.
         * @param name The debug name for the buffer.
         * @param descriptor The buffer to create. It needs a size and at least one usage.
         * @returns The buffer, which must be destroyed with `DestroyBuffer`, or `FailedToCreateVulkanBuffer`. */
        [[nodiscard]] Expected<VulkanBuffer> CreateBuffer(std::string_view name, const BufferDescriptor &descriptor);

        /** @brief Creates a sampler. Shaders can then access it through the descriptor heap. Only call this from the
         * thread that called `Initialize`. If the heap has no free slot, shaders use the fallback instead.
         * @param name The debug name for the sampler.
         * @param descriptor The sampler to create. `MaxAnisotropy` is reduced to the maximum that the GPU allows.
         * @returns The sampler, which must be destroyed with `DestroySampler`, or `FailedToCreateVulkanSampler`. */
        [[nodiscard]] Expected<VulkanSampler> CreateSampler(std::string_view name, const SamplerDescriptor &descriptor);

        /** @brief Creates a shader module.
         * @param name The debug name for the shader module.
         * @param blob The compiled shader. The name of its entry point isn't copied, so it must outlive the module.
         * @returns The module, which must be destroyed with `DestroyShaderModule`, or one of these errors:
         * - `FailedToReadSpirvShader` if the blob has no entry point name, or if its size isn't valid for a shader.
         * - `FailedToCreateVulkanShaderModule` if Vulkan can't create the module. */
        [[nodiscard]] Expected<VulkanShaderModule> CreateShaderModule(std::string_view name, const ShaderBlob &blob);

        /** @brief Creates a graphics pipeline.
         * @param name The debug name for the graphics pipeline.
         * @param descriptor The pipeline to create.
         * @param shaderModules One module for each shader key that `descriptor` sets, in the order in which it declares
         * them.
         * @returns The pipeline, which must be destroyed with `DestroyPipeline`, or an error:
         * `FailedToCreateVulkanGraphicsPipeline`, or the status code of the pipeline layout if that couldn't be
         * created. */
        [[nodiscard]] Expected<VulkanPipeline>
        CreateGraphicsPipeline(std::string_view name, const GraphicsPipelineDescriptor &descriptor, const std::span<const VulkanShaderModule> shaderModules);

        /** @brief Creates a compute pipeline.
         * @param name The debug name for the compute pipeline.
         * @param descriptor The pipeline to create.
         * @param shaderModule The module of its compute shader.
         * @returns The pipeline, which must be destroyed with `DestroyPipeline`, or an error:
         * `FailedToCreateVulkanComputePipeline`, or the status code of the pipeline layout if that couldn't be created.
         */
        [[nodiscard]] Expected<VulkanPipeline>
        CreateComputePipeline(std::string_view name, const ComputePipelineDescriptor &descriptor, const VulkanShaderModule &shaderModule);

        /** @brief Destroys an image, its view and its memory immediately, and frees its slots in the descriptor heap. The
         * GPU must be finished with it. Only call this from the thread that called `Initialize`.
         * @param image An image from `CreateImage`, never one of the swapchain's. A null image is ignored. */
        void DestroyImage(VulkanImage image);

        /** @brief Destroys a buffer and its memory immediately, so the GPU must be finished with it.
         * @param buffer A buffer from `CreateBuffer`. A null buffer is ignored. */
        void DestroyBuffer(VulkanBuffer buffer);

        /** @brief Destroys a sampler immediately, and frees its slot in the descriptor heap. The GPU must be finished with
         * it. Only call this from the thread that called `Initialize`.
         * @param sampler A sampler from `CreateSampler`. A null sampler is ignored. */
        void DestroySampler(VulkanSampler sampler);

        /** @brief Destroys a shader module. Pipelines that were built from it stay valid.
         * @param shaderModule A module from `CreateShaderModule`. A null module is ignored. */
        void DestroyShaderModule(VulkanShaderModule shaderModule);

        /** @brief Destroys a pipeline immediately, so the GPU must be finished with it.
         * @param pipeline A pipeline from `CreateGraphicsPipeline` or `CreateComputePipeline`. A null pipeline is
         * ignored. */
        void DestroyPipeline(VulkanPipeline pipeline);

        /** @brief Returns how much memory an image needs, as the driver reports it.
         *
         * `vkGetDeviceImageMemoryRequirements` (Vulkan 1.3 or VK_KHR_maintenance4) answers this from a
         * `VkImageCreateInfo` without creating an image, so the frame graph can use it while it is still planning. An
         * estimate from the CPU must not be used instead. Only the driver knows the tiling, the packing of the mip tail
         * and the alignment, and if the size is too small, two resources overlap in memory.
         * @param descriptor The descriptor of the image.
         * @returns The size, the alignment and the memory types that an image from `CreateImage` needs. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const;

        /** @brief Returns how much memory a buffer needs, as `vkGetDeviceBufferMemoryRequirements` reports it.
         * @param descriptor The descriptor of the buffer. It needs a size and at least one usage.
         * @returns The size, the alignment and the memory types that a buffer from `CreateBuffer` needs. */
        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const;

        /** @brief Blocks until the GPU has finished all its work. This uses every queue, so only the thread that
         * created them may call it. */
        void WaitIdle() const;

        /** @brief Replaces the surface of the window. The swapchain of the old surface must already be destroyed. Never
         * call this if the renderer is headless.
         * @returns `Successful`, or `FailedToCreateSurface`. After a failure, there is no surface. */
        [[nodiscard]] StatusCode RecreateSurface();

        /** @brief Returns whether present fences are available. A present signals its fence once its semaphore and its
         * swapchain may be destroyed. */
        [[nodiscard]] VE_INLINE bool HasPresentFences() const noexcept {
            return mHasPresentFences;
        }

        /** @brief Sets the name of a GPU object, which tools such as RenderDoc and the validation messages show. It
         * does nothing if `DeviceCreationInfo::EnableDebugNames` and validation are both off.
         *
         * The driver allocates a copy of the name, so call this when you create the object, and not in every frame.
         * @param name The name to show, in UTF-8. Only its first 255 bytes are used.
         * @param objectType The type of the object.
         * @param objectHandle The handle of the object, cast to an integer.
         * @returns `Successful`, also if this machine doesn't support names. Otherwise,
         * `FailedToCreateVulkanObjectDebugName` if there is no device or no object, or if the driver fails. */
        StatusCode SetDebugName(std::string_view name, VkObjectType objectType, u64 objectHandle);

        // -----------------------------------------------------------------------------------------------
        // TODO: The following methods are temporary, only meant for testing, remove them once done.
        /** @brief Copies an image to the CPU, and waits for the graphics queue. This submits work, so only the thread
         * that created the queues may call it.
         * @param image A BGRA8 image that was created with `TextureUsage::CopySrc`. It must be in the layout for
         * copying from it.
         * @returns The captured image, or an error: `FailedToCreateCommandPool`, `FailedToAllocateCommandBuffer`,
         * `FailedToCreateVulkanBuffer`, or `FailedToReadbackVulkanImage` if the image is null or the copy failed. */
        [[nodiscard]] Expected<CapturedImage> ReadbackImage(VulkanImage image);
        // -----------------------------------------------------------------------------------------------

    private:
        /** @brief Tracks the CPU memory that the driver allocates. It must be declared first, so that it outlives
         * everything that was created with it. */
        VulkanHostAllocator mHostAllocator{};

        /** @brief What the selected GPU supports. */
        VulkanDeviceCapabilities mCapabilities{};

        /** @brief The settings that the context was created with. */
        DeviceCreationInfo mDeviceCreationInfo;

        /** @brief The requirements that a GPU must meet to be selected. */
        DeviceRequirements mDeviceRequirements{};

        /** @brief The checks that the validation layer performs. */
        ValidationConfig mValidationConfig{};

        /** @brief How many errors the validation layer has reported. It is atomic, because the layer reports an error
         * on the thread that made the call. */
        std::atomic<u32> mValidationErrorCount{ 0 };

        /** @brief The Vulkan instance. */
        VkInstance mVkInstance{ VK_NULL_HANDLE };

        /** @brief Passes validation messages to the log. It is null without validation. */
        VkDebugUtilsMessengerEXT mVkDebugMessenger{ VK_NULL_HANDLE };

        /** @brief The surface of the window. It is null if the renderer is headless. */
        VkSurfaceKHR mVkSurface{ VK_NULL_HANDLE };

        /** @brief The selected GPU. */
        VkPhysicalDevice mVkPhysicalDevice{ VK_NULL_HANDLE };

        /** @brief The logical device of the selected GPU. */
        VkDevice mVkDevice{ VK_NULL_HANDLE };

        /** @brief The queue for drawing and presenting. */
        VulkanQueue mGraphicsQueue{ QueueType::Graphics };

        /** @brief The queue for compute work. */
        VulkanQueue mComputeQueue{ QueueType::Compute };

        /** @brief The queue for copies. */
        VulkanQueue mTransferQueue{ QueueType::Transfer };

        /** @brief The allocator for GPU memory. */
        VmaAllocator mVmaAllocator{ VK_NULL_HANDLE };

        // ------------------------------------
        // TODO: May need to remove these from here.
        /** @brief Builds every pipeline, and owns the pipeline layouts, which the pipelines share. */
        VulkanPipelineBuilder mPipelineBuilder{ this };

        // TODO: Shader modules.
        /** @brief Returned by `Heap`. */
        VulkanDescriptorHeap mHeap{ this };

        /** @brief The driver's pipeline cache. It is null if there is no cache folder, or if the cache couldn't be
         * created. */
        VkPipelineCache mVkPipelineCache{ VK_NULL_HANDLE };

        /** @brief The hash of the file that the pipeline cache was loaded from. If the cache hasn't changed, it isn't
         * written again. */
        HashBuilder::Hash mPipelineCacheHash{ 0 };

        /** @brief Whether `Initialize` has succeeded. */
        bool mContextCreated{ false };

        /** @brief Whether the instance has `VK_KHR_surface_maintenance1`. The KHR device extension for present fences
         * needs it. */
        bool mHasSurfaceMaintenanceKHR{ false };

        /** @brief Whether the instance has `VK_EXT_surface_maintenance1`. The EXT device extension for present fences
         * needs it. */
        bool mHasSurfaceMaintenanceEXT{ false };

        /** @brief Whether the device was created with one of the two extensions for present fences. */
        bool mHasPresentFences{ false };

        /** @brief Whether rendering must stop for good. It is atomic, because recording can fail on any thread that
         * records commands. */
        std::atomic<bool> mDeviceLost{ false };

        // The steps of `Initialize`, in order. Each step needs the ones before it, and returns `Successful` or the
        // reason why it failed.
        /** @brief Loads Vulkan and creates the instance. The validation layer is included if it is requested and
         * installed. */
        StatusCode createInstance();

        /** @brief Creates the surface of the window. This fails without a window, so a headless context skips it. */
        StatusCode createSurface();

        /** @brief Selects the best GPU that meets `mDeviceRequirements`. */
        StatusCode selectPhysicalDevice();

        /** @brief Creates the device and its queues. */
        StatusCode createLogicalDevice();

        /** @brief Creates `mVmaAllocator`. */
        StatusCode initializeVulkanMemoryAllocator();

        /** @brief Creates `mVkPipelineCache` from the file in the cache folder. The cache starts empty if the file is
         * missing, or if it was created by another GPU or driver. A failure here never prevents the startup. */
        void createPipelineCache();

        /** @brief Writes `mVkPipelineCache` to the cache folder, if it has changed since it was loaded. */
        void savePipelineCache();

        /** @brief Destroys the surface, if there is one. Its swapchain must already be destroyed. */
        void destroySurface();
    };

} // namespace Vulkyrie
