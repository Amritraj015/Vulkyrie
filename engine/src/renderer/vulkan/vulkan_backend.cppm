export module vulkyrie.renderer.vulkan.vulkan_backend;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.vulkan.vulkan_context;
import vulkyrie.renderer.vulkan.vulkan_command_pool;
import vulkyrie.renderer.vulkan.vulkan_types;
import vulkyrie.types;

export namespace Vulkyrie {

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
