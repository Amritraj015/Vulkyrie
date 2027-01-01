module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.viewport_types;

namespace Vulkyrie {

    namespace {

        inline constexpr usize kMaxBarriersPerCall = 64;

        inline constexpr std::array<StaticString, static_cast<usize>(QueueType::Count)> kCommandBufferNames{
#define X(name) #name "QueueCommandBuffer",
            VE_RENDERER_QUEUE_TYPES(X)
#undef X
        };

        [[nodiscard]] VE_INLINE constexpr StaticString toCommandBufferDebugName(QueueType queueType) {
            return kCommandBufferNames[static_cast<usize>(queueType)];
        }

        /** @brief Describes an attachment for `vkCmdBeginRendering`.
         * @param image The image to draw into.
         * @param layout The layout that the image is in after the frame graph's barrier.
         * @param load What the image contains at the start.
         * @param store What happens to the contents at the end.
         * @param clearValue The value that `LoadOp::Clear` fills the image with. */
        [[nodiscard]] VE_INLINE constexpr VkRenderingAttachmentInfo
        toVkAttachment(const VulkanImage &image, ImageLayout layout, LoadOp load, StoreOp store, VkClearValue clearValue) {
            VASSERT(1 == image.Mips && 1 == image.Layers, "An attachment must have one mip and one layer: its view covers the whole image.");

            return {
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .pNext = VK_NULL_HANDLE,
                .imageView = image.ImageViewHandle,
                .imageLayout = ToVkImageLayout(layout),
                .resolveMode = VK_RESOLVE_MODE_NONE,
                .resolveImageView = VK_NULL_HANDLE,
                .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .loadOp = ToVkAttachmentLoadOp(load),
                .storeOp = ToVkAttachmentStoreOp(store),
                .clearValue = clearValue,
            };
        }

    } // namespace

    VulkanCommandList::VulkanCommandList(VulkanContext *context, VkCommandBuffer commandBuffer, enum QueueType queueType)
        : pContext(context)
        , mVkCommandBufferHandle(commandBuffer)
        , mQueueType(queueType) {
    }

    std::expected<VulkanCommandList, StatusCode> VulkanCommandList::Create(VulkanContext *context, VkCommandPool pool, enum QueueType queueType) {
        const VkCommandBufferAllocateInfo allocateInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .commandPool = pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };

        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

        VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkAllocateCommandBuffers(context->Device(), &allocateInfo, &commandBuffer),
                                           StatusCode::FailedToAllocateCommandBuffer);

        context->SetDebugName(toCommandBufferDebugName(queueType), VK_OBJECT_TYPE_COMMAND_BUFFER, reinterpret_cast<u64>(commandBuffer));

        return VulkanCommandList{ context, commandBuffer, queueType };
    }

    void VulkanCommandList::Begin() {
        mStatistics = {};

        const VkCommandBufferBeginInfo beginInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = VK_NULL_HANDLE,
        };

        VE_VK_MARK_DEVICE_LOST_ON_FAILURE(pContext, vkBeginCommandBuffer(mVkCommandBufferHandle, &beginInfo));
    }

    void VulkanCommandList::End() {
        VE_VK_MARK_DEVICE_LOST_ON_FAILURE(pContext, vkEndCommandBuffer(mVkCommandBufferHandle));
    }

    void VulkanCommandList::BeginRendering(const RenderingInfo<VulkanImage> &info) {
        VASSERT(info.Colors.size() <= kMaxColorAttachments, "Too many color attachments (allowed: {}, found: {})", kMaxColorAttachments, info.Colors.size());

        std::array<VkRenderingAttachmentInfo, kMaxColorAttachments> colors;
        VkRenderingAttachmentInfo depth;

        for (usize i = 0; i < info.Colors.size(); ++i) {
            const auto &[image, options, store] = info.Colors[i];
            const VkClearValue clearValue{ .color = { .float32 = { options.ClearColor.r, options.ClearColor.g, options.ClearColor.b, options.ClearColor.a } } };

            colors[i] = toVkAttachment(*image, ImageLayout::ColorAttachment, options.Load, store, clearValue);
        }

        const bool hasDepth = nullptr != info.Depth.Image;

        if (hasDepth) {
            const auto &[image, options, store] = info.Depth;
            const VkClearValue clearValue{ .depthStencil = { .depth = options.ClearDepth, .stencil = 0 } };

            depth = toVkAttachment(*image, ImageLayout::DepthStencilAttachment, options.Load, store, clearValue);
        }

        const VkRenderingInfo renderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .pNext = VK_NULL_HANDLE, .flags = 0,
            .renderArea = {
                .offset = { .x = 0, .y = 0 },
                .extent = { .width = info.Extents.Width, .height = info.Extents.Height },
            },
            .layerCount = 1,
            .viewMask = 0,
            .colorAttachmentCount = static_cast<u32>(info.Colors.size()),
            .pColorAttachments = colors.data(),
            .pDepthAttachment = hasDepth ? &depth : VK_NULL_HANDLE,
            .pStencilAttachment = VK_NULL_HANDLE,
        };

        vkCmdBeginRendering(mVkCommandBufferHandle, &renderingInfo);
    }

    void VulkanCommandList::EndRendering() {
        vkCmdEndRendering(mVkCommandBufferHandle);
    }

    void VulkanCommandList::SetViewport(const ViewportRect &rect) {
        const VkViewport viewport{
            .x = rect.X,
            .y = rect.Y + rect.Height,
            .width = rect.Width,
            .height = -rect.Height,
            .minDepth = f32(0.0),
            .maxDepth = f32(1.0),
        };

        // The index of the first viewport that the command updates.
        constexpr u32 firstViewport{ 0 };

        // The number of viewports that the command updates.
        constexpr u32 viewportCount{ 1 };

        vkCmdSetViewport(mVkCommandBufferHandle, firstViewport, viewportCount, &viewport);
    }

    void VulkanCommandList::SetScissor(const ScissorRect &rect) {
        const VkRect2D scissor{
            .offset = { .x = rect.X, .y = rect.Y },
            .extent = { .width = rect.Width, .height = rect.Height },
        };

        vkCmdSetScissor(mVkCommandBufferHandle, 0, 1, &scissor);
    }

    void VulkanCommandList::BindPipeline(const VulkanPipeline &pipeline) {
        ++mStatistics.PipelineBinds;

        vkCmdBindPipeline(
            mVkCommandBufferHandle, pipeline.IsCompute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.PipelineHandle);
    }

    void VulkanCommandList::Draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
        ++mStatistics.DrawCalls;

        vkCmdDraw(mVkCommandBufferHandle, vertexCount, instanceCount, firstVertex, firstInstance);
    }

#if VE_PROFILING
    void VulkanCommandList::WriteTimestamp(const VulkanTimestampPool &pool, u32 index) {
        if (VK_NULL_HANDLE != pool.Handle()) {
            vkCmdWriteTimestamp2(mVkCommandBufferHandle, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool.Handle(), index);
        }
    }
#endif

    void VulkanCommandList::BeginLabel(StaticString name) {
        if (nullptr == vkCmdBeginDebugUtilsLabelEXT) {
            return;
        }

        const VkDebugUtilsLabelEXT label{ .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT, .pNext = VK_NULL_HANDLE, .pLabelName = name.Data(), .color = {} };

        vkCmdBeginDebugUtilsLabelEXT(mVkCommandBufferHandle, &label);
    }

    void VulkanCommandList::EndLabel() {
        // This checks the function that begins a label, as `BeginLabel` does, because a list must not end a label that
        // it never began.
        if (nullptr != vkCmdBeginDebugUtilsLabelEXT) {
            vkCmdEndDebugUtilsLabelEXT(mVkCommandBufferHandle);
        }
    }

    void VulkanCommandList::EmitBarriers(ImageBarriers imageBarriers, BufferBarriers bufferBarriers) {
        if (imageBarriers.empty() && bufferBarriers.empty()) {
            return;
        }

        ++mStatistics.BarrierBatches;

        std::array<VkImageMemoryBarrier2, kMaxBarriersPerCall> images;
        std::array<VkBufferMemoryBarrier2, kMaxBarriersPerCall> buffers;

        while (!imageBarriers.empty() || !bufferBarriers.empty()) {
            const usize imageCount = std::min(imageBarriers.size(), kMaxBarriersPerCall);
            const usize bufferCount = std::min(bufferBarriers.size(), kMaxBarriersPerCall);

            for (usize i = 0; i < imageCount; ++i) {
                const auto &ib = imageBarriers[i];
                VASSERT(ImageLayout::Undefined != ib.After.Layout, "An image barrier cannot end in an undefined layout.");

                images[i] = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                              .pNext = VK_NULL_HANDLE,
                              .srcStageMask = ToVkPipelineStages(ib.Before.Stages),
                              .srcAccessMask = ToVkAccessFlags(ib.Before.Access),
                              .dstStageMask = ToVkPipelineStages(ib.After.Stages),
                              .dstAccessMask = ToVkAccessFlags(ib.After.Access),
                              .oldLayout = ToVkImageLayout(ib.Before.Layout),
                              .newLayout = ToVkImageLayout(ib.After.Layout),
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = ib.Image.ImageHandle,
                              .subresourceRange = {
                                  .aspectMask = ToVkImageAspect(ib.Image.Format),
                                  .baseMipLevel = 0,
                                  .levelCount = VK_REMAINING_MIP_LEVELS,
                                  .baseArrayLayer = 0,
                                  .layerCount = VK_REMAINING_ARRAY_LAYERS,
                              } };
            }

            for (usize i = 0; i < bufferCount; ++i) {
                const auto &bb = bufferBarriers[i];

                buffers[i] = {
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                    .pNext = VK_NULL_HANDLE,
                    .srcStageMask = ToVkPipelineStages(bb.Before.Stages),
                    .srcAccessMask = ToVkAccessFlags(bb.Before.Access),
                    .dstStageMask = ToVkPipelineStages(bb.After.Stages),
                    .dstAccessMask = ToVkAccessFlags(bb.After.Access),
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = bb.Buffer.BufferHandle,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
            }

            const VkDependencyInfo dependencyInfo{
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .pNext = VK_NULL_HANDLE,
                .dependencyFlags = 0,
                .memoryBarrierCount = 0,
                .pMemoryBarriers = VK_NULL_HANDLE,
                .bufferMemoryBarrierCount = static_cast<u32>(bufferCount),
                .pBufferMemoryBarriers = buffers.data(),
                .imageMemoryBarrierCount = static_cast<u32>(imageCount),
                .pImageMemoryBarriers = images.data(),
            };

            vkCmdPipelineBarrier2(mVkCommandBufferHandle, &dependencyInfo);

            imageBarriers = imageBarriers.subspan(imageCount);
            bufferBarriers = bufferBarriers.subspan(bufferCount);
        }
    }

} // namespace Vulkyrie
