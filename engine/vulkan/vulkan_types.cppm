module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_types;

import std;
import vulkyrie.memory.allocators.tracked_std_allocator;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.constants;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.formats;

namespace Vulkyrie {

    /** @brief The Vulkan version that the instance is created with. The engine doesn't use anything newer. */
    inline constexpr u32 kVulkanApiVersion{ VK_API_VERSION_1_4 };

    /** @brief A `std::vector` whose memory counts as rendering memory. */
    template <typename T> using RendererVector = TrackedVector<T, MemoryTag::Rendering>;

    // The following GPU objects are plain handles. Copying one doesn't copy the object, and only the context can
    // destroy it.

    /** @brief An image, its view and its memory. */
    struct VulkanImage final {
        /** @brief The image. */
        VkImage ImageHandle{ VK_NULL_HANDLE };

        /** @brief The view of the whole image. It is null for an image that is only copied to or from. */
        VkImageView ImageViewHandle{ VK_NULL_HANDLE };

        /** @brief The memory of the image. It is null for a swapchain image, which the window system owns. */
        VmaAllocation ImageAllocation{ VK_NULL_HANDLE };

        /** @brief The format of the image and its view. */
        VkFormat Format{ VK_FORMAT_UNDEFINED };

        /** @brief The size of the largest mip, in pixels. */
        Extent3D Extents{ 0, 0, 0 };

        /** @brief The bindless index, with which shaders sample the image. It is `kInvalidRendererIndex` if the image was
         * created without `TextureUsage::Sampled`. */
        u32 BindlessIndex{ kInvalidRendererIndex };

        /** @brief The bindless index, with which shaders write the image. They only reach its first mip. It is
         * `kInvalidRendererIndex` if the image was created without `TextureUsage::Storage`. */
        u32 StorageBindlessIndex{ kInvalidRendererIndex };

        /** @brief The number of mips. */
        u16 Mips{ 0 };

        /** @brief The number of array layers. A cube map has 6. */
        u16 Layers{ 0 };

        /** @brief Returns whether this refers to an image. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != ImageHandle;
        }
    };

    /** @brief A buffer and its memory. */
    struct VulkanBuffer final {
        /** @brief The buffer. */
        VkBuffer BufferHandle{ VK_NULL_HANDLE };

        /** @brief The buffer's memory. */
        VmaAllocation BufferAllocation{ VK_NULL_HANDLE };

        /** @brief The address at which the CPU can access the buffer. It is null if the CPU can't access it. */
        std::byte *Mapped{ nullptr };

        /** @brief The address at which shaders can access the buffer. It is 0 unless the buffer was created with
         * `BufferUsage::DeviceAddress`. */
        VkDeviceAddress Address{ 0 };

        /** @brief The requested size in bytes. */
        u64 Size{ 0 };

        /** @brief Returns whether this refers to a buffer. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != BufferHandle;
        }
    };

    /** @brief How a shader filters a texture, and what it reads beyond the edges of the texture. */
    struct VulkanSampler final {
        /** @brief The sampler. */
        VkSampler SamplerHandle{ VK_NULL_HANDLE };

        /** @brief The bindless index, with which shaders find the sampler. */
        u32 BindlessIndex{ kInvalidRendererIndex };

        /** @brief Returns whether this refers to a sampler. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != SamplerHandle;
        }
    };

    /** @brief A graphics or compute pipeline. */
    struct VulkanPipeline final {
        /** @brief The pipeline. */
        VkPipeline PipelineHandle{ VK_NULL_HANDLE };

        /** @brief The layout that the pipeline was created with. `VulkanPipelineBuilder` owns it and shares it between
         * pipelines, so never destroy it here. */
        VkPipelineLayout LayoutHandle{ VK_NULL_HANDLE };

        /** @brief True for a compute pipeline, false for a graphics pipeline. */
        bool IsCompute{ false };

        /** @brief Returns whether this refers to a pipeline. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != PipelineHandle;
        }
    };

    /** @brief A compiled shader that pipelines can be built from. */
    struct VulkanShaderModule final {
        /** @brief The shader module. */
        VkShaderModule ModuleHandle{ VK_NULL_HANDLE };

        /** @brief The name of the shader's entry point. It isn't copied, so the string must outlive the shader module.
         */
        const char *EntryPoint{ nullptr };

        /** @brief Returns whether this refers to a shader module. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != ModuleHandle;
        }
    };

    static_assert(std::is_trivially_copyable_v<VulkanImage>, "VulkanImage must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanBuffer>, "VulkanBuffer must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanSampler>, "VulkanSampler must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanPipeline>, "VulkanPipeline must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanShaderModule>, "VulkanShaderModule must be trivially copyable");

    /** @brief A semaphore that a submit waits on or signals. */
    struct VulkanSemaphoreSubmit final {
        /** @brief The semaphore, which can be binary or a timeline. A null semaphore is ignored. */
        VkSemaphore Semaphore{ VK_NULL_HANDLE };

        /** @brief The timeline value to wait for or to signal. It is ignored for a binary semaphore. */
        u64 Value{ 0 };

        /** @brief For a wait, the stages that wait. For a signal, the stages that must finish first. */
        VkPipelineStageFlags2 StageFlags{ VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
    };

    /** @brief The checks that the validation layer performs. Each comment starts with the name of the layer's setting. */
    struct ValidationConfig final {
        // validate_core: Checks whether the API is used correctly. This is cheap and on by default.
        VkBool32 Core = VK_TRUE;

        // thread_safety: Checks whether commands are recorded safely from several threads. This has an additional cost.
        VkBool32 ThreadSafety = VK_TRUE;

        // validate_sync: Checks the synchronization, such as the barriers of the frame graph. The cost is moderate.
        VkBool32 Sync = VK_FALSE;

        // syncval_submit_time_validation: Also checks across submits. This has an additional cost.
        VkBool32 SyncSubmitTime = VK_FALSE;

        // gpuav_enable: Checks shaders while they run on the GPU. This is the slowest check, so it is off by default.
        VkBool32 GpuAV = VK_FALSE;

        // gpuav_select_instrumented_shaders: Only checks selected shaders, which reduces the cost.
        VkBool32 GpuAVSelectiveShaders = VK_FALSE;

        // validate_best_practices: Warns about code that doesn't follow the best practices. This is cheap.
        VkBool32 BestPractices = VK_FALSE;

        // Shows the output of printf calls in shaders. The layer doesn't allow this together with gpuav.
        VkBool32 DebugPrintf = VK_FALSE;
    };

    // -----------------------------------------------------------------------------
    // Memory topology
    // -----------------------------------------------------------------------------

    /** @brief A memory heap, such as VRAM. `Budget` and `Usage` stay 0 if the device can't report them. */
    struct VulkanMemoryHeap final {
        u64 Size = 0;
        u64 Budget = 0;
        u64 Usage = 0;
        VkMemoryHeapFlags Flags = 0;

        /** @brief Formats this heap as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    /** @brief A memory type: the heap that it belongs to, and how the CPU and the GPU can access it. */
    struct VulkanMemoryType final {
        u32 HeapIndex = 0;
        VkMemoryPropertyFlags Properties = 0;

        /** @brief Formats this memory type as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    /** @brief All memory heaps and types of a device, and their totals. */
    struct VulkanDeviceMemoryCapabilities final {
        RendererVector<VulkanMemoryHeap> Heaps;
        RendererVector<VulkanMemoryType> Types;

        u64 DeviceLocalBytes = 0;
        u64 HostVisibleBytes = 0;
        u64 DeviceLocalBudgetBytes = 0;

        // Budget and Usage change all the time. To decide what stays in memory, query them again in every frame.
        bool HasMemoryBudget = false;

        /** @brief Formats the memory topology, including every heap and type, as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Queue topology
    // -----------------------------------------------------------------------------

    /** @brief A queue family and the kinds of work that it supports. */
    struct VulkanQueueFamilyCapabilities final {
        u32 FamilyIndex = 0;
        u32 QueueCount = 0;
        u32 TimestampValidBits = 0;
        VkQueueFlags Flags = 0;

        bool SupportsGraphics = false;
        bool SupportsCompute = false;
        bool SupportsTransfer = false;
        bool SupportsSparseBinding = false;
        bool SupportsPresent = false;

        /** @brief Formats this queue family as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    /** @brief The index that means that no queue family was found. */
    inline constexpr u32 kInvalidQueueFamilyIndex = std::numeric_limits<u32>::max();

    /** @brief All queue families of a device, and the ones that were chosen for each kind of work. */
    struct VulkanDeviceQueueCapabilities final {
        RendererVector<VulkanQueueFamilyCapabilities> Families;

        u32 GraphicsFamily = kInvalidQueueFamilyIndex;
        u32 ComputeFamily = kInvalidQueueFamilyIndex;
        u32 TransferFamily = kInvalidQueueFamilyIndex;
        u32 PresentFamily = kInvalidQueueFamilyIndex;

        bool HasDedicatedComputeQueue = false;
        bool HasDedicatedTransferQueue = false;

        // "Async" only means that there is a separate queue family. Whether the work really runs at the same time
        // depends on the GPU. It can't be queried, only measured.
        bool SupportsAsyncCompute = false;
        bool SupportsAsyncTransfer = false;

        /** @brief Formats the queue topology, including every family, as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Device limits
    // -----------------------------------------------------------------------------

    /** @brief The maximum sizes and counts of a device, and the alignments that it requires. */
    struct VulkanDeviceLimits final {
        u32 MaxTexture1DDim = 0;
        u32 MaxTexture2DDim = 0;
        u32 MaxTexture3DDim = 0;
        u32 MaxTextureCubeDim = 0;
        u32 MaxTextureArrayLayers = 0;

        u32 MaxColorAttachments = 0;
        u32 MaxViewports = 0;
        u32 MaxViewportDimensions[2]{};
        u32 MaxFramebufferWidth = 0;
        u32 MaxFramebufferHeight = 0;
        u32 MaxFramebufferLayers = 0;

        u32 MaxPushConstantBytes = 0;

        u32 MaxComputeWorkgroupSize[3]{};
        u32 MaxComputeWorkgroupCount[3]{};
        u32 MaxComputeWorkgroupInvocations = 0;

        u64 MinUniformBufferAlign = 0;
        u64 MinStorageBufferAlign = 0;
        u64 MinTexelBufferOffsetAlign = 0;
        u64 OptimalBufferCopyAlign = 0;
        u64 OptimalBufferCopyRowPitchAlign = 0;
        u64 MinMemoryMapAlign = 0;
        u64 NonCoherentAtomSize = 0;

        // The required distance between buffers and images that are in the same allocation, such as the transient
        // resources of the frame graph.
        u64 BufferImageGranularity = 0;

        f32 MaxSamplerAnisotropy = 0.0f;
        u32 MaxSamplerAllocationCount = 0;

        u64 MaxUniformBufferRange = 0;
        u64 MaxStorageBufferRange = 0;
        u64 MaxMemoryAllocationSize = 0;
        u32 MaxTexelBufferElements = 0;

        u32 MaxVertexInputAttributes = 0;
        u32 MaxVertexInputBindings = 0;
        u32 MaxVertexInputAttributeOffset = 0;
        u32 MaxVertexInputBindingStride = 0;

        VkSampleCountFlags FramebufferColorSampleCounts = 0;
        VkSampleCountFlags FramebufferDepthSampleCounts = 0;

        // The number of nanoseconds per timestamp tick. The number of valid bits is different for each queue family.
        f32 TimestampPeriodNs = 0.0f;
        bool TimestampComputeAndGraphics = false;

        /** @brief Formats the device limits as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Descriptor/bindless limits
    // -----------------------------------------------------------------------------

    /** @brief What a device supports in a bindless descriptor heap, and how large that heap can be. */
    struct VulkanDeviceDescriptorCapabilities final {
        // The single descriptor indexing features. A heap that only needs bindless sampled images should check those,
        // and not the combined value.
        bool DescriptorIndexing = false;
        bool RuntimeDescriptorArray = false;
        bool PartiallyBound = false;
        bool VariableDescriptorCount = false;
        bool UpdateUnusedWhilePending = false;

        bool UpdateAfterBindSampledImages = false;
        bool UpdateAfterBindStorageImages = false;
        bool UpdateAfterBindStorageBuffers = false;
        bool UpdateAfterBindUniformBuffers = false;
        bool UpdateAfterBindSamplers = false;

        bool SampledImageDynamicIndexing{ false };
        bool StorageImageDynamicIndexing{ false };

        bool SampledImageNonUniformIndexing = false;
        bool StorageImageNonUniformIndexing = false;
        bool StorageBufferNonUniformIndexing = false;
        bool UniformBufferNonUniformIndexing = false;

        u32 MaxUpdateAfterBindDescriptors = 0;
        u32 MaxUpdateAfterBindSampledImages = 0;
        u32 MaxUpdateAfterBindStorageImages = 0;
        u32 MaxUpdateAfterBindUniformBuffers = 0;
        u32 MaxUpdateAfterBindStorageBuffers = 0;
        u32 MaxUpdateAfterBindSamplers = 0;

        u32 MaxPerStageUpdateAfterBindSamplers = 0;
        u32 MaxPerStageUpdateAfterBindSampledImages = 0;
        u32 MaxPerStageUpdateAfterBindStorageImages = 0;
        u32 MaxPerStageUpdateAfterBindUniformBuffers = 0;
        u32 MaxPerStageUpdateAfterBindStorageBuffers = 0;
        u32 MaxPerStageUpdateAfterBindResources = 0;

        // The smaller of the limits per set and per stage. On several drivers, the limit per stage is the smaller one,
        // so a heap that only respects the limit per set would be too large for a shader.
        u32 MaxBindlessTextures = 0;
        u32 MaxBindlessStorageImages = 0;
        u32 MaxBindlessBuffers = 0;
        u32 MaxBindlessSamplers = 0;

        /** @brief Formats the descriptor and bindless limits as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Subgroups
    // -----------------------------------------------------------------------------

    /** @brief The subgroup size, and the operations that subgroups support. */
    struct VulkanDeviceSubgroupCapabilities final {
        u32 Size = 0;
        u32 MinSize = 0;
        u32 MaxSize = 0;
        VkShaderStageFlags SupportedStages = 0;
        VkSubgroupFeatureFlags SupportedOperations = 0;

        /** @brief Formats the subgroup capabilities as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Mesh shader
    // -----------------------------------------------------------------------------

    /** @brief Whether a device supports mesh and task shaders, and their limits. */
    struct VulkanDeviceMeshShaderCapabilities final {
        bool Supported = false;
        bool TaskShader = false;
        bool MultiviewMeshShader = false;

        u32 MaxMeshWorkgroupInvocations = 0;
        u32 MaxMeshWorkgroupSize[3]{};
        u32 MaxMeshWorkgroupCount[3]{};
        u32 MaxMeshOutputVertices = 0;
        u32 MaxMeshOutputPrimitives = 0;
        u32 MaxMeshSharedMemorySize = 0;

        u32 MaxTaskWorkgroupInvocations = 0;
        u32 MaxTaskWorkgroupSize[3]{};
        u32 MaxTaskWorkgroupCount[3]{};
        u32 MaxTaskPayloadSize = 0;

        u32 MaxPreferredMeshWorkgroupInvocations = 0;
        u32 MaxPreferredTaskWorkgroupInvocations = 0;
        bool PrefersLocalInvocationVertexOutput = false;
        bool PrefersCompactVertexOutput = false;

        /** @brief Formats the mesh shader capabilities as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Ray tracing
    // -----------------------------------------------------------------------------

    /** @brief Whether a device supports ray tracing, and its limits. */
    struct VulkanDeviceRayTracingCapabilities final {
        bool AccelerationStructure = false;
        bool Pipeline = false;
        bool RayQuery = false;

        u32 MaxRecursionDepth = 0;
        u32 ShaderGroupHandleSize = 0;
        u32 ShaderGroupHandleAlignment = 0;
        u32 ShaderGroupBaseAlignment = 0;

        // The maximum of width * height * depth for vkCmdTraceRaysKHR. The limit for each dimension follows from the
        // limits for compute workgroups.
        u32 MaxRayDispatchInvocations = 0;
        u64 MaxRayDispatchDim[3]{};

        /** @brief Formats the ray tracing capabilities as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Feature set
    // -----------------------------------------------------------------------------

    /** @brief The optional features that a device supports. Supported doesn't mean enabled. `RequiredDeviceFeatures()`
     * lists the ones that the engine needs. */
    struct VulkanDeviceFeatureSet final {
        bool SamplerAnisotropy = false;
        bool ImageCubeArray = false;
        bool IndependentBlend = false;
        bool MultiDrawIndirect = false;
        bool ShaderInt16 = false;
        bool ShaderInt64 = false;
        bool ShaderFloat64 = false;
        bool FragmentStoresAndAtomics = false;
        bool ShaderStorageImageMultisample = false;
        bool TextureCompressionBC = false;
        bool PipelineStatisticsQuery = false;

        bool ShaderDrawParameters = false;

        bool ShaderInt8 = false;
        bool ShaderFloat16 = false;
        bool DrawIndirectCount = false;
        bool HostQueryReset = false;
        bool TimelineSemaphore = false;
        bool BufferDeviceAddress = false;
        bool ScalarBlockLayout = false;
        bool SamplerFilterMinmax = false;
        bool StorageBuffer8BitAccess = false;
        bool VulkanMemoryModel = false;

        bool DynamicRendering = false;
        bool Synchronization2 = false;
        bool Maintenance4 = false;
        bool ShaderDemoteToHelperInvocation = false;
        bool SubgroupSizeControl = false;
        bool ComputeFullSubgroups = false;

        // Whether every feature that the bindless heap needs is supported.
        bool Bindless = false;

        bool MeshShader = false;
        bool RayTracingAccelerationStructure = false;
        bool RayTracingPipeline = false;
        bool RayQuery = false;
        bool ExtendedDynamicState3 = false;
        bool GraphicsPipelineLibrary = false;
        bool SwapchainMaintenance1 = false;

        /** @brief Formats the feature set as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Complete normalized capability set
    // -----------------------------------------------------------------------------

    /** @brief The identity of the Vulkan device, such as its name and its versions. */
    struct VulkanDeviceIdentity final : DeviceIdentity {
        u8 PipelineCacheUUID[VK_UUID_SIZE]{};
        u32 RawVendorID{};
    };

    /** @brief Everything that the engine knows about a GPU. */
    struct VulkanDeviceCapabilities final {
        VulkanDeviceIdentity Identity;
        VulkanDeviceLimits Limits;
        VulkanDeviceMeshShaderCapabilities MeshShaders;
        VulkanDeviceMemoryCapabilities Memory;
        VulkanDeviceDescriptorCapabilities Descriptors;
        VulkanDeviceQueueCapabilities Queues;
        VulkanDeviceRayTracingCapabilities RayTracing;
        VulkanDeviceFeatureSet Features;
        VulkanDeviceSubgroupCapabilities Subgroups;

        // This owns the names. Don't replace it with a RendererVector<const char*> that points to a temporary buffer.
        RendererVector<VkExtensionProperties> Extensions;

        // The lower of the API versions of the instance and the device.
        u32 EffectiveApiVersion = VK_API_VERSION_1_0;

        /** @brief Returns whether the device supports an extension. This compares all names one after another, so don't
         * call it in every frame.
         * @param name The full name of the extension. */
        [[nodiscard]] bool HasExtension(const char *name) const {
            for (const auto &extension : Extensions) {
                if (std::strcmp(extension.extensionName, name) == 0) return true;
            }

            return false;
        }

        /** @brief Formats every section of this capability set as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;

        /** @brief Fills in the `DeviceCapabilities`, which are independent of the backend, from the Vulkan fields.
         *
         * This must run before `ToDeviceCapabilities`, which only returns the result. */
        void Normalize();

        /** @brief Returns the capabilities that every backend reports, as the last `Normalize` wrote them. */
        [[nodiscard]] const DeviceCapabilities &ToDeviceCapabilities() const {
            return mCapabilities;
        }

    private:
        /** @brief Returned by `ToDeviceCapabilities`. */
        DeviceCapabilities mCapabilities;
    };

    /** @brief What a device needs in addition to the features in `RequiredDeviceFeatures()`. */
    struct DeviceRequirements final {
        u32 MinimumApiVersion{ VK_API_VERSION_1_3 };

        u32 MinimumBindlessTextures{ 65'536 };

        // This is false for a renderer without a window.
        bool RequirePresent{ true };

        // The swapchain extension must be checked separately, even if a queue family can present.
        // vkGetPhysicalDeviceSurfaceSupportKHR belongs to the instance extension VK_KHR_surface and says nothing about
        // this device extension.
        static constexpr std::array<const char *, 1> PRESENT_EXTENSIONS{ VK_KHR_SWAPCHAIN_EXTENSION_NAME };

        /** @brief Returns the device extensions that a device must support and that are enabled when it is created.
         * @returns The names of the extensions. */
        [[nodiscard]] std::span<const char *const> Extensions() const {
            return RequirePresent ? std::span<const char *const>{ PRESENT_EXTENSIONS } : std::span<const char *const>{};
        }
    };

} // namespace Vulkyrie
