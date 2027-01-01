export module vulkyrie.vulkan.vulkan_renderer;

import vulkyrie.renderer.renderer;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.core.types;

// These modules are private. Nothing in them is exported.
export import :internal.vulkan_backend;
export import :internal.vulkan_command_list;
export import :internal.vulkan_command_pool;
export import :internal.vulkan_context;
export import :internal.vulkan_descriptor_heap;
export import :internal.vulkan_device_selection;
export import :internal.vulkan_host_allocator;
export import :internal.vulkan_instance_layers;
export import :internal.vulkan_pipeline_builder;
export import :internal.vulkan_queue;
export import :internal.vulkan_swapchain;
export import :internal.vulkan_timestamp_pool;
export import :internal.vulkan_types;
export import :internal.vulkan_utilities;

export namespace Vulkyrie {

    /** @brief Creates the Vulkan renderer.
     * @param info The device creation info.
     * @returns The renderer. Its context isn't initialized yet.
     */
    [[nodiscard]] Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &info);

} // namespace Vulkyrie
