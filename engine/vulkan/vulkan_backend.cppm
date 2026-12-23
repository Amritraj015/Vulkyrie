export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_backend;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import :internal.vulkan_context;
import :internal.vulkan_command_pool;
import :internal.vulkan_types;
import vulkyrie.core.types;

namespace Vulkyrie {

    struct VulkanBackend final {
        // Types.
        using Context = VulkanContext;
        using Queue = VulkanQueue;
        using CommandList = VulkanCommandList;
        using CommandPool = VulkanCommandPool;
        using Swapchain = VulkanSwapchain;

        // Handles.
        using Image = VulkanImage;
        using Buffer = VulkanBuffer;
        using Sampler = VulkanSampler;
        using Pipeline = VulkanPipeline;
        using ShaderModule = VulkanShaderModule;

        // Types
        using SemaphoreSubmit = VulkanSemaphoreSubmit;

        static constexpr StaticString kName = "Vulkan";
        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kUsesBindlessHeap = true;
        static constexpr bool kHasTimelineSync = true;
        static constexpr bool kHasExplicitBarriers = true;
        static constexpr bool kHasMemoryAliasing = true;
        static constexpr bool kRecordsInParallel = true;
    };

} // namespace Vulkyrie
