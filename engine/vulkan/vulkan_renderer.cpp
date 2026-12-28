module;

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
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

    // No pass creates a texture or buffer through the frame graph yet, so nothing else checks these two types against this backend.
    // The concept only looks at their function signatures; the bodies compile once a pass uses them.
    static_assert(FrameGraphResourceType<FrameGraphTexture<VulkanBackend>, VulkanBackend>,
                  "FrameGraphTexture does not satisfy the frame graph resource concept for VulkanBackend.");
    static_assert(FrameGraphResourceType<FrameGraphBuffer<VulkanBackend>, VulkanBackend>,
                  "FrameGraphBuffer does not satisfy the frame graph resource concept for VulkanBackend.");

    // TODO: This is temporary and is only used for testing while the rendering is being built.
    void RecordTriangle(bool presents, VulkanCommandList &list, const VulkanContext &context, const VulkanImage &acquiredImage, const VulkanImage &depthImage) {
        // transition the color and depth images
        VkImageMemoryBarrier2 barrier1{};
        barrier1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier1.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier1.srcAccessMask = 0;
        barrier1.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier1.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        barrier1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier1.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier1.image = acquiredImage.ImageHandle;
        barrier1.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier1.subresourceRange.baseMipLevel = 0;
        barrier1.subresourceRange.levelCount = 1;
        barrier1.subresourceRange.baseArrayLayer = 0;
        barrier1.subresourceRange.layerCount = 1;

        VkImageMemoryBarrier2 barrier2{};
        barrier2.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier2.pNext = nullptr;
        barrier2.srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        barrier2.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier2.dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT; // both specified to control memory access at both stages (write)
        barrier2.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        barrier2.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier2.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        barrier2.image = depthImage.ImageHandle;
        barrier2.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        barrier2.subresourceRange.baseMipLevel = 0;
        barrier2.subresourceRange.levelCount = 1;
        barrier2.subresourceRange.baseArrayLayer = 0;
        barrier2.subresourceRange.layerCount = 1;
        std::array layoutBarriers{ barrier1, barrier2 };

        VkDependencyInfo depInfo{};
        depInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        depInfo.imageMemoryBarrierCount = static_cast<u32>(layoutBarriers.size());
        depInfo.pImageMemoryBarriers = layoutBarriers.data();
        vkCmdPipelineBarrier2(list.Handle(), &depInfo);

        // setup the attachments (color and depth) and begin rendering (dynamic)
        VkRenderingAttachmentInfo colorAttachInfo{};
        colorAttachInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachInfo.imageView = acquiredImage.ImageViewHandle;
        colorAttachInfo.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachInfo.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // clear the image
        colorAttachInfo.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // keep data for presentation
        colorAttachInfo.clearValue.color = { { 0.01f, 0.01f, 0.01f, 1 } };

        VkRenderingAttachmentInfo depthAttachInfo{};
        depthAttachInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthAttachInfo.imageView = depthImage.ImageViewHandle;
        depthAttachInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAttachInfo.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;       // clear the depth data
        depthAttachInfo.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // don't care after rendering
        depthAttachInfo.clearValue.depthStencil = { 1.0f, 0 };

        const auto extents = acquiredImage.Extents;
        const u32 swapchainWidth = extents.Width;
        const u32 swapchainHeight = extents.Height;

        VkRenderingInfo renderingInfo{};
        renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        renderingInfo.renderArea = { .offset{ .x = 0, .y = 0 }, .extent{ .width = swapchainWidth, .height = swapchainHeight } };
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &colorAttachInfo;
        renderingInfo.pDepthAttachment = &depthAttachInfo;

        // begin dynamic rendering
        vkCmdBeginRendering(list.Handle(), &renderingInfo);
        {
            // set the viewport and scissor state
            VkViewport viewport{};
            viewport.x = 0;
            viewport.y = 0;
            viewport.width = static_cast<f32>(swapchainWidth);
            viewport.height = static_cast<f32>(swapchainHeight);
            viewport.minDepth = 0.0f;
            viewport.maxDepth = 1.0f;
            vkCmdSetViewport(list.Handle(), 0, 1, &viewport);

            VkRect2D scissor{ .offset{ .x = 0, .y = 0 }, .extent{ .width = swapchainWidth, .height = swapchainHeight } };
            vkCmdSetScissor(list.Handle(), 0, 1, &scissor);

            // draw our triangle
            vkCmdBindPipeline(list.Handle(), VK_PIPELINE_BIND_POINT_GRAPHICS, context.GetGraphicsPipeline());
            vkCmdDraw(list.Handle(), 3, 1, 0, 0);
        }
        // end dynamic rendering
        vkCmdEndRendering(list.Handle());

        // transition the image from color attachment to presentation so we can show it
        VkImageMemoryBarrier2 presentLayoutBarrier{};
        presentLayoutBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        presentLayoutBarrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        presentLayoutBarrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        presentLayoutBarrier.dstStageMask =
            presents ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        presentLayoutBarrier.dstAccessMask = presents ? VK_ACCESS_2_NONE : VK_ACCESS_2_TRANSFER_READ_BIT;
        presentLayoutBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        presentLayoutBarrier.newLayout = presents ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        presentLayoutBarrier.image = acquiredImage.ImageHandle;
        presentLayoutBarrier.subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        VkDependencyInfo presentDepInfo{};
        presentDepInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        presentDepInfo.imageMemoryBarrierCount = 1;
        presentDepInfo.pImageMemoryBarriers = &presentLayoutBarrier;
        vkCmdPipelineBarrier2(list.Handle(), &presentDepInfo);
    }

    // Compiles every member function of these for Vulkan, so that an error in one that nothing calls yet fails the build.
    template class DeletionQueue<VulkanBackend>;
    template class TransientRegistry<VulkanBackend>;
    template class TransientPool<VulkanBackend>;
    template class FrameContext<VulkanBackend>;
    template class Device<VulkanBackend>;
    template class PipelineCache<VulkanBackend>;
    template class ShaderModuleCache<VulkanBackend>;
    template class RendererImpl<VulkanBackend>;

    Scope<Renderer> CreateVulkanRenderer(const DeviceCreationInfo &info) {
        return CreateScope<RendererImpl<VulkanBackend>>(info);
    }

} // namespace Vulkyrie
