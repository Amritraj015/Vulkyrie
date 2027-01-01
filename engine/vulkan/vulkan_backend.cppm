export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_backend;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import :internal.vulkan_context;
import :internal.vulkan_command_pool;
import :internal.vulkan_timestamp_pool;
import :internal.vulkan_types;
import vulkyrie.core.types;

namespace Vulkyrie {

    /** @brief Tells the renderer's templates which types to use for Vulkan, and what the Vulkan backend supports.
     * `RendererBackend` explains each member. */
    struct VulkanBackend final {
        // Objects that do the work.
        using Context = VulkanContext;
        using Queue = VulkanQueue;
        using CommandList = VulkanCommandList;
        using CommandPool = VulkanCommandPool;
        using Swapchain = VulkanSwapchain;
#if VE_PROFILING
        using TimestampPool = VulkanTimestampPool;
#endif

        // Handles to GPU objects.
        using Image = VulkanImage;
        using Buffer = VulkanBuffer;
        using Sampler = VulkanSampler;
        using Pipeline = VulkanPipeline;
        using ShaderModule = VulkanShaderModule;

        // One semaphore that `Submit` waits on or signals.
        using SemaphoreSubmit = VulkanSemaphoreSubmit;

        static constexpr StaticString kName = "Vulkan";
        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kHasExplicitBarriers = true;
        static constexpr bool kHasMemoryAliasing = false; // TODO: Will need to turn this back on.
        static constexpr bool kRecordsInParallel = true;
    };

} // namespace Vulkyrie
