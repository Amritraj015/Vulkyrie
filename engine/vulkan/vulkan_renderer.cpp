module;

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.pass_timer;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.resources.frame_graph_buffer;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import vulkyrie.core.types;
import vulkyrie.rhi.device_creation_info;

namespace Vulkyrie {

    static_assert(RendererBackend<VulkanBackend>, "VulkanBackend does not satisfy RendererBackend concept.");

    // Compile every member function of these templates for Vulkan. Otherwise, an error in a function that nothing calls
    // yet would stay unnoticed.
    // - Frame graph
    template class FrameGraph<VulkanBackend>;
    template class FrameGraphTexture<VulkanBackend>;
    template class FrameGraphBuffer<VulkanBackend>;

    // - Backend
    template class DeletionQueue<VulkanBackend>;
    template class TransientRegistry<VulkanBackend>;
    template class TransientPool<VulkanBackend>;
    template class FrameContext<VulkanBackend>;
    template class Device<VulkanBackend>;
    template class PipelineCache<VulkanBackend>;
    template class ShaderModuleCache<VulkanBackend>;
    template class RendererImpl<VulkanBackend>;

#if VE_PROFILING
    template class PassTimer<VulkanBackend>;
#endif

    Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &info) {
        return CreateScope<RendererImpl<VulkanBackend>>(info);
    }

} // namespace Vulkyrie
