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

    /** @brief The Vulkan version the instance is created with, and the highest one the engine uses. */
    inline constexpr u32 VULKAN_API_VERSION{ VK_API_VERSION_1_4 };

    /** @brief A `std::vector` whose memory is counted as rendering memory. */
    template <typename T> using RendererVector = TrackedVector<T, MemoryTag::Rendering>;

    // The GPU objects below are plain handles. Copying one doesn't copy the object, and nothing is freed until the context destroys it.

    /** @brief An image, its view and its memory. */
    struct VulkanImage final {
        /** @brief The image. */
        VkImage ImageHandle{ VK_NULL_HANDLE };

        /** @brief The view of the whole image. Null for an image that is only copied to or from. */
        VkImageView ImageViewHandle{ VK_NULL_HANDLE };

        /** @brief The image's memory. Null for a swapchain image, which the window system owns. */
        VmaAllocation ImageAllocation{ VK_NULL_HANDLE };

        /** @brief The format of the image and its view. */
        VkFormat Format{ VK_FORMAT_UNDEFINED };

        /** @brief The size of the largest mip, in pixels. */
        Extent3D Extents{ 0, 0, 0 };

        /** @brief The number shaders find the image by. `kInvalidRendererIndex` if they can't reach it. */
        u32 BindlessIndex{ kInvalidRendererIndex };

        /** @brief How many mips the image has. */
        u16 Mips{ 0 };

        /** @brief How many array layers the image has. A cube map has 6. */
        u16 Layers{ 0 };

        /** @brief Returns whether this names an image. */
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

        /** @brief Where the CPU reads or writes the buffer. Null if it can't. */
        std::byte *Mapped{ nullptr };

        /** @brief The pointer shaders read the buffer through. 0 unless it was created with `BufferUsage::DeviceAddress`. */
        VkDeviceAddress Address{ 0 };

        /** @brief The size that was asked for, in bytes. */
        u64 Size{ 0 };

        /** @brief Returns whether this names a buffer. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != BufferHandle;
        }
    };

    /** @brief How a shader filters a texture and reads past its edges. */
    struct VulkanSampler final {
        /** @brief The sampler. */
        VkSampler SamplerHandle{ VK_NULL_HANDLE };

        /** @brief The number shaders find the sampler by. `kInvalidRendererIndex` if they can't reach it. */
        u32 BindlessIndex{ kInvalidRendererIndex };

        /** @brief Returns whether this names a sampler. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != SamplerHandle;
        }
    };

    /** @brief A pipeline, for drawing or for compute work. */
    struct VulkanPipeline final {
        /** @brief The pipeline. */
        VkPipeline PipelineHandle{ VK_NULL_HANDLE };

        /** @brief The layout it was created with. `VulkanPipelineBuilder` owns it and shares it between pipelines, so never destroy it here. */
        VkPipelineLayout LayoutHandle{ VK_NULL_HANDLE };

        /** @brief True for compute work, false for drawing. */
        bool IsCompute{ false };

        /** @brief Returns whether this names a pipeline. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != PipelineHandle;
        }
    };

    /** @brief A compiled shader, ready to build pipelines from. */
    struct VulkanShaderModule final {
        /** @brief The shader module. */
        VkShaderModule ModuleHandle{ VK_NULL_HANDLE };

        /** @brief The name of the function the GPU starts at. Not copied, so the string must outlive the shader module. */
        const char *EntryPoint{ nullptr };

        /** @brief Returns whether this names a shader module. */
        [[nodiscard]] VE_INLINE bool Valid() const noexcept {
            return VK_NULL_HANDLE != ModuleHandle;
        }
    };

    static_assert(std::is_trivially_copyable_v<VulkanImage>, "VulkanImage must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanBuffer>, "VulkanBuffer must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanSampler>, "VulkanSampler must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanPipeline>, "VulkanPipeline must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<VulkanShaderModule>, "VulkanShaderModule must be trivially copyable");

    /** @brief One semaphore to wait on or signal in a submit. */
    struct VulkanSemaphoreSubmit final {
        /** @brief Binary or timeline. A null semaphore is skipped. */
        VkSemaphore Semaphore{ VK_NULL_HANDLE };

        /** @brief The timeline value to wait for or signal. Ignored for a binary semaphore. */
        u64 Value{ 0 };

        /** @brief The stages that wait, or that must finish before the signal. */
        VkPipelineStageFlags2 StageFlags{ VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
    };

    /** @brief Which checks the validation layer runs. The name after each is the layer's own setting. */
    struct ValidationConfig final {
        // Core correctness — cheap, on by default
        VkBool32 Core = VK_TRUE;         // validate_core
        VkBool32 ThreadSafety = VK_TRUE; // thread_safety — separate cost, exercises parallel command recording

        // Synchronization — moderate cost, directly relevant to frame graph barrier work
        VkBool32 Sync = VK_FALSE;           // validate_sync
        VkBool32 SyncSubmitTime = VK_FALSE; // syncval_submit_time_validation — sub-option, extra cost

        // GPU-assisted — heaviest cost, opt-in only
        VkBool32 GpuAV = VK_FALSE;                 // gpuav_enable
        VkBool32 GpuAVSelectiveShaders = VK_FALSE; // gpuav_select_instrumented_shaders — scope cost to specific shaders

        // Best practices — cheap, informational
        VkBool32 BestPractices = VK_FALSE; // validate_best_practices

        // Shader debug printf — mutually exclusive with gpuav (layer-enforced)
        VkBool32 DebugPrintf = VK_FALSE;
    };

    // -----------------------------------------------------------------------------
    // Memory topology
    // -----------------------------------------------------------------------------

    /** @brief One pool of physical memory, such as VRAM. `Budget` and `Usage` stay 0 if the device can't report them. */
    struct VulkanMemoryHeap final {
        u64 Size = 0;
        u64 Budget = 0;
        u64 Usage = 0;
        VkMemoryHeapFlags Flags = 0;

        /** @brief Formats this heap as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    /** @brief One kind of memory: the heap it comes from, and what the CPU and GPU can do with it. */
    struct VulkanMemoryType final {
        u32 HeapIndex = 0;
        VkMemoryPropertyFlags Properties = 0;

        /** @brief Formats this memory type as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    /** @brief Every memory heap and type of a device, with totals. */
    struct VulkanDeviceMemoryCapabilities final {
        RendererVector<VulkanMemoryHeap> Heaps;
        RendererVector<VulkanMemoryType> Types;

        u64 DeviceLocalBytes = 0;
        u64 HostVisibleBytes = 0;
        u64 DeviceLocalBudgetBytes = 0;

        // Budget/Usage are transient. Re-query per frame for residency decisions.
        bool HasMemoryBudget = false;

        /** @brief Formats the memory topology, including every heap and type, as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Queue topology
    // -----------------------------------------------------------------------------

    /** @brief One queue family, and the kinds of work it takes. */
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

    /** @brief Means that no queue family was found. */
    inline constexpr u32 kInvalidQueueFamilyIndex = std::numeric_limits<u32>::max();

    /** @brief Every queue family of a device, and the ones chosen for each kind of work. */
    struct VulkanDeviceQueueCapabilities final {
        RendererVector<VulkanQueueFamilyCapabilities> Families;

        u32 GraphicsFamily = kInvalidQueueFamilyIndex;
        u32 ComputeFamily = kInvalidQueueFamilyIndex;
        u32 TransferFamily = kInvalidQueueFamilyIndex;
        u32 PresentFamily = kInvalidQueueFamilyIndex;

        bool HasDedicatedComputeQueue = false;
        bool HasDedicatedTransferQueue = false;

        // "Async" here means a distinct queue family, not a guarantee of
        // concurrent execution -- that is implementation-defined and must be
        // measured, not queried.
        bool SupportsAsyncCompute = false;
        bool SupportsAsyncTransfer = false;

        /** @brief Formats the queue topology, including every family, as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Device limits
    // -----------------------------------------------------------------------------

    /** @brief The largest sizes and counts a device allows, and the alignments it needs. */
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

        // Needed to compute safe offsets when aliasing buffers and images in one
        // allocation, e.g. the frame graph's transient resource pool.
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

        // Nanoseconds per timestamp tick. Valid-bit counts are per queue family.
        f32 TimestampPeriodNs = 0.0f;
        bool TimestampComputeAndGraphics = false;

        /** @brief Formats the device limits as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Descriptor/bindless limits
    // -----------------------------------------------------------------------------

    /** @brief What a device allows in the big table that shaders find resources in by number, and how large that table can be. */
    struct VulkanDeviceDescriptorCapabilities final {
        // Individual descriptor-indexing bits. A heap that only needs bindless
        // sampled images should test those bits rather than the aggregate.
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

        // min(per-set, per-stage). The per-stage cap is the binding one on several
        // drivers, so a per-set-only heap size is not achievable in a shader.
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

    /** @brief How many shader invocations run as one group, and what they can do together. */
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

    /** @brief Whether a device has mesh and task shaders, and their limits. */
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

    /** @brief Whether a device can trace rays, and its limits. */
    struct VulkanDeviceRayTracingCapabilities final {
        bool AccelerationStructure = false;
        bool Pipeline = false;
        bool RayQuery = false;

        u32 MaxRecursionDepth = 0;
        u32 ShaderGroupHandleSize = 0;
        u32 ShaderGroupHandleAlignment = 0;
        u32 ShaderGroupBaseAlignment = 0;

        // width * height * depth passed to vkCmdTraceRaysKHR must not exceed this.
        // Per-dimension caps derive from the compute workgroup limits.
        u32 MaxRayDispatchInvocations = 0;
        u64 MaxRayDispatchDim[3]{};

        /** @brief Formats the ray tracing capabilities as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;
    };

    // -----------------------------------------------------------------------------
    // Feature set
    // -----------------------------------------------------------------------------

    /** @brief The optional features a device supports. Supported doesn't mean enabled. `RequiredDeviceFeatures()` lists the ones the engine needs. */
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

        // Every bit the bindless heap actually depends on, ANDed together.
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

    /** @brief Basic details about the Vulkan device. */
    struct VulkanDeviceIdentity final : DeviceIdentity {
        u8 PipelineCacheUUID[VK_UUID_SIZE]{};
        u32 RawVendorID{};
    };

    /** @brief Everything the engine knows about one GPU. */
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

        // Owns the name storage. Do not replace with RendererVector<const char*>
        // pointing at a temporary enumeration buffer.
        RendererVector<VkExtensionProperties> Extensions;

        // min(instance apiVersion, device apiVersion).
        u32 EffectiveApiVersion = VK_API_VERSION_1_0;

        /** @brief Returns whether the device supports an extension. Compares names one by one, so keep it out of per-frame code.
         * @param name The extension's full name. */
        [[nodiscard]] bool HasExtension(const char *name) const {
            for (const auto &extension : Extensions) {
                if (std::strcmp(extension.extensionName, name) == 0) return true;
            }

            return false;
        }

        /** @brief Formats every section of this capability set as a human-readable block.
         * @returns One `key: value` pair per line, with no trailing newline. */
        [[nodiscard]] std::string ToString() const;

        /** @brief Projects the backend-specific fields onto the backend-agnostic `DeviceCapabilities`.
         *
         * Must run before `ToDeviceCapabilities`, which only hands back what this wrote. */
        void Normalize();

        /** @brief Returns the part that every backend reports, as `Normalize` last wrote it. */
        [[nodiscard]] const DeviceCapabilities &ToDeviceCapabilities() const {
            return mCapabilities;
        }

    private:
        /** @brief What `ToDeviceCapabilities` returns. */
        DeviceCapabilities mCapabilities;
    };

    /** @brief What a device needs besides the features in `RequiredDeviceFeatures()`. */
    struct DeviceRequirements final {
        u32 MinimumApiVersion = VK_API_VERSION_1_3;

        // False for a renderer without a window.
        bool RequirePresent = true;

        // vkGetPhysicalDeviceSurfaceSupportKHR belongs to the instance extension VK_KHR_surface, so a
        // family that can present doesn't imply this device extension.
        static constexpr std::array<const char *, 1> PRESENT_EXTENSIONS{ VK_KHR_SWAPCHAIN_EXTENSION_NAME };

        /** @brief Lists the device extensions to check for during selection and to enable at device creation.
         * @returns The extension names. */
        [[nodiscard]] std::span<const char *const> Extensions() const {
            return RequirePresent ? std::span<const char *const>{ PRESENT_EXTENSIONS } : std::span<const char *const>{};
        }
    };

} // namespace Vulkyrie
