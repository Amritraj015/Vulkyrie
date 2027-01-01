module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.viewport_types;
import tests.vulkan.function_override;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;

namespace {

    /** @brief One call to `vkCmdSetViewport`. */
    struct ViewportCall final {
        u32 First{};
        std::vector<VkViewport> Viewports;
    };

    std::vector<ViewportCall> sViewportCalls;

    VKAPI_ATTR void VKAPI_CALL recordSetViewport(VkCommandBuffer, u32 first, u32 count, const VkViewport *viewports) {
        sViewportCalls.push_back({ .First = first, .Viewports = { viewports, viewports + count } });
    }

    std::vector<VkRect2D> sScissors;

    VKAPI_ATTR void VKAPI_CALL recordSetScissor(VkCommandBuffer, u32 first, u32 count, const VkRect2D *scissors) {
        CHECK(first == 0);
        sScissors.append_range(std::span{ scissors, count });
    }

    /** @brief One call to `vkCmdBeginRendering`, with copies of its attachments. */
    struct RenderingCall final {
        VkRenderingInfo Info{};
        std::vector<VkRenderingAttachmentInfo> Colors;
        std::optional<VkRenderingAttachmentInfo> Depth;
    };

    std::vector<RenderingCall> sRenderingCalls;

    VKAPI_ATTR void VKAPI_CALL recordBeginRendering(VkCommandBuffer, const VkRenderingInfo *info) {
        sRenderingCalls.push_back({
            .Info = *info,
            .Colors = { info->pColorAttachments, info->pColorAttachments + info->colorAttachmentCount },
            .Depth = nullptr == info->pDepthAttachment ? std::nullopt : std::optional{ *info->pDepthAttachment },
        });
    }

    u32 sEndRenderingCalls = 0;

    VKAPI_ATTR void VKAPI_CALL recordEndRendering(VkCommandBuffer) {
        ++sEndRenderingCalls;
    }

    /** @brief Returns an image that can be an attachment, and whose view has the given handle. */
    [[nodiscard]] VulkanImage attachmentImage(u64 view) {
        return { .ImageViewHandle = reinterpret_cast<VkImageView>(view), .Mips = 1, .Layers = 1 };
    }

    VKAPI_ATTR VkResult VKAPI_CALL beginSuccessfully(VkCommandBuffer, const VkCommandBufferBeginInfo *) {
        return VK_SUCCESS;
    }

    std::vector<std::pair<VkPipelineBindPoint, VkPipeline>> sBinds;

    VKAPI_ATTR void VKAPI_CALL recordBindPipeline(VkCommandBuffer, VkPipelineBindPoint bindPoint, VkPipeline pipeline) {
        sBinds.emplace_back(bindPoint, pipeline);
    }

    std::vector<std::array<u32, 4>> sDraws;

    VKAPI_ATTR void VKAPI_CALL recordDraw(VkCommandBuffer, u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
        sDraws.push_back({ vertexCount, instanceCount, firstVertex, firstInstance });
    }

    std::vector<std::string> sLabels;

    VKAPI_ATTR void VKAPI_CALL recordBeginLabel(VkCommandBuffer, const VkDebugUtilsLabelEXT *label) {
        CHECK(label->sType == VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
        CHECK(label->pNext == nullptr);
        sLabels.emplace_back(label->pLabelName);
    }

    VKAPI_ATTR void VKAPI_CALL recordEndLabel(VkCommandBuffer) {
        sLabels.emplace_back("End");
    }

    /** @brief One call to `vkCmdPipelineBarrier2`. Its arrays are copied, because the originals don't exist anymore
     * after the call. */
    struct BarrierCall final {
        VkDependencyInfo Info{};
        std::vector<VkImageMemoryBarrier2> Images;
        std::vector<VkBufferMemoryBarrier2> Buffers;
    };

    std::vector<BarrierCall> sBarrierCalls;

    VKAPI_ATTR void VKAPI_CALL recordPipelineBarrier(VkCommandBuffer, const VkDependencyInfo *info) {
        sBarrierCalls.push_back({
            .Info = *info,
            .Images = { info->pImageMemoryBarriers, info->pImageMemoryBarriers + info->imageMemoryBarrierCount },
            .Buffers = { info->pBufferMemoryBarriers, info->pBufferMemoryBarriers + info->bufferMemoryBarrierCount },
        });
    }

    /** @brief Returns barriers for `count` images with the handles 1, 2, 3 and so on. */
    [[nodiscard]] std::vector<ImageBarrier<VulkanImage>> imageBarriers(usize count) {
        std::vector<ImageBarrier<VulkanImage>> barriers(count);

        for (usize i = 0; i < count; ++i) {
            barriers[i].Image.ImageHandle = reinterpret_cast<VkImage>(u64{ i + 1 });
            barriers[i].After = { .Stages = PipelineStage::FragmentShader, .Access = AccessFlags::ShaderSampledRead, .Layout = ImageLayout::ShaderReadOnly };
        }

        return barriers;
    }

    /** @brief Returns barriers for `count` buffers with the handles 1, 2, 3 and so on. */
    [[nodiscard]] std::vector<BufferBarrier<VulkanBuffer>> bufferBarriers(usize count) {
        std::vector<BufferBarrier<VulkanBuffer>> barriers(count);

        for (usize i = 0; i < count; ++i) {
            barriers[i].Buffer.BufferHandle = reinterpret_cast<VkBuffer>(u64{ i + 1 });
            barriers[i].After = { .Stages = PipelineStage::VertexShader, .Access = AccessFlags::ShaderStorageRead };
        }

        return barriers;
    }

    /** @brief Returns how many image barriers and buffer barriers each recorded call had. */
    [[nodiscard]] std::vector<std::pair<usize, usize>> callSizes() {
        std::vector<std::pair<usize, usize>> sizes;

        for (const BarrierCall &call : sBarrierCalls) {
            sizes.emplace_back(call.Images.size(), call.Buffers.size());
        }

        return sizes;
    }

} // namespace

TEST_CASE("VulkanCommandList::SetViewport - flips Y and stays inside the given area", "[vulkan][commandlist]") {
    sViewportCalls.clear();
    const FunctionOverride setViewport(vkCmdSetViewport, &recordSetViewport);

    VulkanCommandList list;
    list.SetViewport({ .X = 10.0F, .Y = 20.0F, .Width = 300.0F, .Height = 200.0F });

    REQUIRE(sViewportCalls.size() == 1);
    CHECK(sViewportCalls[0].First == 0);
    REQUIRE(sViewportCalls[0].Viewports.size() == 1);

    // The height is negative, so y is the bottom edge.
    const VkViewport &viewport = sViewportCalls[0].Viewports[0];
    CHECK(viewport.x == 10.0F);
    CHECK(viewport.y == 220.0F);
    CHECK(viewport.width == 300.0F);
    CHECK(viewport.height == -200.0F);
    CHECK(viewport.minDepth == 0.0F);
    CHECK(viewport.maxDepth == 1.0F);
}

TEST_CASE("VulkanCommandList::SetScissor - passes the area on unchanged", "[vulkan][commandlist]") {
    sScissors.clear();
    const FunctionOverride setScissor(vkCmdSetScissor, &recordSetScissor);

    VulkanCommandList list;
    list.SetScissor({ .X = 10, .Y = 20, .Width = 300, .Height = 200 });

    REQUIRE(sScissors.size() == 1);
    CHECK(sScissors[0].offset.x == 10);
    CHECK(sScissors[0].offset.y == 20);
    CHECK(sScissors[0].extent.width == 300);
    CHECK(sScissors[0].extent.height == 200);
}

TEST_CASE("VulkanCommandList::BeginRendering - passes on every attachment, in the layout its barrier ends in", "[vulkan][commandlist]") {
    sRenderingCalls.clear();
    const FunctionOverride beginRendering(vkCmdBeginRendering, &recordBeginRendering);

    const std::array images{ attachmentImage(1), attachmentImage(2), attachmentImage(3), attachmentImage(4) };
    const std::array colors{
        ColorAttachment<VulkanImage>{ .Image = &images[0], .Options = { .ClearColor = glm::vec4(0.1F, 0.2F, 0.3F, 0.4F) } },
        ColorAttachment<VulkanImage>{ .Image = &images[1], .Options = { .Load = LoadOp::Load }, .Store = StoreOp::DontCare },
        ColorAttachment<VulkanImage>{ .Image = &images[2], .Options = { .Load = LoadOp::DontCare } },
    };
    const DepthAttachment<VulkanImage> depth{ .Image = &images[3], .Options = { .ClearDepth = 0.25F }, .Store = StoreOp::DontCare };

    VulkanCommandList list;
    list.BeginRendering({ .Extents = Extent2D{ 640, 480 }, .Colors = colors, .Depth = depth });

    REQUIRE(sRenderingCalls.size() == 1);

    const RenderingCall &call = sRenderingCalls[0];
    CHECK(call.Info.sType == VK_STRUCTURE_TYPE_RENDERING_INFO);
    CHECK(call.Info.pNext == nullptr);
    CHECK(call.Info.flags == 0);
    CHECK(call.Info.renderArea.offset.x == 0);
    CHECK(call.Info.renderArea.offset.y == 0);
    CHECK(call.Info.renderArea.extent.width == 640);
    CHECK(call.Info.renderArea.extent.height == 480);
    CHECK(call.Info.layerCount == 1);
    CHECK(call.Info.viewMask == 0);
    CHECK(call.Info.pStencilAttachment == nullptr);

    REQUIRE(call.Colors.size() == 3);

    for (usize i = 0; i < call.Colors.size(); ++i) {
        CAPTURE(i);
        CHECK(call.Colors[i].sType == VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        CHECK(call.Colors[i].pNext == nullptr);
        CHECK(call.Colors[i].imageView == images[i].ImageViewHandle);
        CHECK(call.Colors[i].imageLayout == ToVkImageLayout(ImageLayout::ColorAttachment));
        CHECK(call.Colors[i].resolveMode == VK_RESOLVE_MODE_NONE);
    }

    CHECK(call.Colors[0].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);
    CHECK(call.Colors[0].storeOp == VK_ATTACHMENT_STORE_OP_STORE);
    CHECK(std::ranges::equal(call.Colors[0].clearValue.color.float32, std::array{ 0.1F, 0.2F, 0.3F, 0.4F }));
    CHECK(call.Colors[1].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    CHECK(call.Colors[1].storeOp == VK_ATTACHMENT_STORE_OP_DONT_CARE);
    CHECK(call.Colors[2].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    CHECK(call.Colors[2].storeOp == VK_ATTACHMENT_STORE_OP_STORE);

    REQUIRE(call.Depth.has_value());
    CHECK(call.Depth->sType == VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    CHECK(call.Depth->imageView == images[3].ImageViewHandle);
    CHECK(call.Depth->imageLayout == ToVkImageLayout(ImageLayout::DepthStencilAttachment));
    CHECK(call.Depth->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);
    CHECK(call.Depth->storeOp == VK_ATTACHMENT_STORE_OP_DONT_CARE);
    CHECK(call.Depth->clearValue.depthStencil.depth == 0.25F);
    CHECK(call.Depth->clearValue.depthStencil.stencil == 0);
}

TEST_CASE("VulkanCommandList::BeginRendering - works without color, without depth, and with as many colors as possible", "[vulkan][commandlist]") {
    sRenderingCalls.clear();
    const FunctionOverride beginRendering(vkCmdBeginRendering, &recordBeginRendering);

    const VulkanImage image = attachmentImage(1);
    const std::vector<ColorAttachment<VulkanImage>> colors(kMaxColorAttachments, { .Image = &image });

    VulkanCommandList list;
    list.BeginRendering({ .Extents = Extent2D{ 1, 1 }, .Colors = colors });
    list.BeginRendering({ .Extents = Extent2D{ 1, 1 }, .Depth = { .Image = &image } });

    REQUIRE(sRenderingCalls.size() == 2);
    CHECK(sRenderingCalls[0].Colors.size() == kMaxColorAttachments);
    CHECK_FALSE(sRenderingCalls[0].Depth.has_value());
    CHECK(sRenderingCalls[1].Colors.empty());
    CHECK(sRenderingCalls[1].Depth.has_value());
}

TEST_CASE("VulkanCommandList::EndRendering - ends the drawing once", "[vulkan][commandlist]") {
    sEndRenderingCalls = 0;
    const FunctionOverride endRendering(vkCmdEndRendering, &recordEndRendering);

    VulkanCommandList list;
    list.EndRendering();

    CHECK(sEndRenderingCalls == 1);
}

TEST_CASE("VulkanCommandList::BindPipeline - binds for drawing or for compute work, as the pipeline says", "[vulkan][commandlist]") {
    sBinds.clear();
    const FunctionOverride bindPipeline(vkCmdBindPipeline, &recordBindPipeline);

    const auto first = reinterpret_cast<VkPipeline>(u64{ 1 });
    const auto second = reinterpret_cast<VkPipeline>(u64{ 2 });

    VulkanCommandList list;
    list.BindPipeline({ .PipelineHandle = first });
    list.BindPipeline({ .PipelineHandle = second, .IsCompute = true });

    CHECK(sBinds ==
          std::vector<std::pair<VkPipelineBindPoint, VkPipeline>>{ { VK_PIPELINE_BIND_POINT_GRAPHICS, first }, { VK_PIPELINE_BIND_POINT_COMPUTE, second } });
}

TEST_CASE("VulkanCommandList::Draw - passes its counts on in order", "[vulkan][commandlist]") {
    sDraws.clear();
    const FunctionOverride draw(vkCmdDraw, &recordDraw);

    VulkanCommandList list;
    list.Draw(3, 4, 5, 6);

    CHECK(sDraws == std::vector<std::array<u32, 4>>{ { 3, 4, 5, 6 } });
}

TEST_CASE("VulkanCommandList::Statistics - counts draws, pipeline binds and barrier batches since Begin", "[vulkan][commandlist]") {
    const FunctionOverride begin(vkBeginCommandBuffer, &beginSuccessfully);
    const FunctionOverride bindPipeline(vkCmdBindPipeline, &recordBindPipeline);
    const FunctionOverride draw(vkCmdDraw, &recordDraw);
    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    VulkanCommandList list;
    CHECK(list.Statistics() == CommandStatistics{});

    // This counts as one draw call, no matter how many instances it draws.
    list.Draw(3, 1000, 0, 0);
    CHECK(list.Statistics() == CommandStatistics{ .DrawCalls = 1 });

    list.BindPipeline({});
    list.BindPipeline({ .IsCompute = true });
    CHECK(list.Statistics() == CommandStatistics{ .DrawCalls = 1, .PipelineBinds = 2 });

    list.EmitBarriers({}, {});
    CHECK(list.Statistics() == CommandStatistics{ .DrawCalls = 1, .PipelineBinds = 2 });

    list.EmitBarriers(imageBarriers(1), {});
    list.EmitBarriers({}, bufferBarriers(1));
    CHECK(list.Statistics() == CommandStatistics{ .DrawCalls = 1, .BarrierBatches = 2, .PipelineBinds = 2 });

    // These are three calls to the driver, but the GPU waits for all of them together.
    sBarrierCalls.clear();
    list.EmitBarriers(imageBarriers(65), bufferBarriers(129));
    CHECK(sBarrierCalls.size() == 3);
    CHECK(list.Statistics() == CommandStatistics{ .DrawCalls = 1, .BarrierBatches = 3, .PipelineBinds = 2 });

    list.Begin();
    CHECK(list.Statistics() == CommandStatistics{});
}

TEST_CASE("VulkanCommandList::EmitBarriers - sends up to 64 of each kind per call", "[vulkan][commandlist]") {
    using Sizes = std::vector<std::pair<usize, usize>>;

    struct Case final {
        usize Images{};
        usize Buffers{};
        Sizes Calls;
    };

    const std::array cases{
        Case{ .Images = 0, .Buffers = 0, .Calls = {} },
        Case{ .Images = 1, .Buffers = 0, .Calls = { { 1, 0 } } },
        Case{ .Images = 0, .Buffers = 1, .Calls = { { 0, 1 } } },
        Case{ .Images = 1, .Buffers = 1, .Calls = { { 1, 1 } } },
        Case{ .Images = 64, .Buffers = 64, .Calls = { { 64, 64 } } },
        Case{ .Images = 65, .Buffers = 0, .Calls = { { 64, 0 }, { 1, 0 } } },
        Case{ .Images = 0, .Buffers = 65, .Calls = { { 0, 64 }, { 0, 1 } } },
        Case{ .Images = 2, .Buffers = 129, .Calls = { { 2, 64 }, { 0, 64 }, { 0, 1 } } },
    };

    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    for (const Case &expected : cases) {
        CAPTURE(expected.Images, expected.Buffers);
        sBarrierCalls.clear();

        VulkanCommandList list;
        list.EmitBarriers(imageBarriers(expected.Images), bufferBarriers(expected.Buffers));

        CHECK(callSizes() == expected.Calls);

        // Every barrier must be sent exactly once and in order, even if several calls are needed.
        u64 nextImage = 1;
        u64 nextBuffer = 1;
        for (const BarrierCall &call : sBarrierCalls) {
            CHECK(call.Info.sType == VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            CHECK(call.Info.pNext == nullptr);
            CHECK(call.Info.dependencyFlags == 0);
            CHECK(call.Info.memoryBarrierCount == 0);

            for (const VkImageMemoryBarrier2 &barrier : call.Images) {
                CHECK(barrier.image == reinterpret_cast<VkImage>(nextImage++));
            }
            for (const VkBufferMemoryBarrier2 &barrier : call.Buffers) {
                CHECK(barrier.buffer == reinterpret_cast<VkBuffer>(nextBuffer++));
            }
        }

        CHECK(nextImage == expected.Images + 1);
        CHECK(nextBuffer == expected.Buffers + 1);
    }
}

TEST_CASE("VulkanCommandList::EmitBarriers - an image barrier covers the whole image", "[vulkan][commandlist]") {
    sBarrierCalls.clear();
    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    const ImageBarrier<VulkanImage> toSampled{
        .Image = { .ImageHandle = reinterpret_cast<VkImage>(u64{ 7 }), .Format = VK_FORMAT_R8G8B8A8_UNORM },
        .Before = { .Stages = PipelineStage::ColorAttachmentOutput,
                    .Access = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite,
                    .Layout = ImageLayout::ColorAttachment },
        .After = { .Stages = PipelineStage::FragmentShader | PipelineStage::ComputeShader,
                   .Access = AccessFlags::ShaderSampledRead,
                   .Layout = ImageLayout::ShaderReadOnly },
    };

    VulkanCommandList list;
    list.EmitBarriers({ &toSampled, 1 }, {});

    REQUIRE(sBarrierCalls.size() == 1);
    REQUIRE(sBarrierCalls[0].Images.size() == 1);

    const VkImageMemoryBarrier2 &barrier = sBarrierCalls[0].Images[0];
    CHECK(barrier.sType == VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    CHECK(barrier.pNext == nullptr);
    CHECK(barrier.srcStageMask == VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
    CHECK(barrier.srcAccessMask == (VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT));
    CHECK(barrier.dstStageMask == (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT));
    CHECK(barrier.dstAccessMask == VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    CHECK(barrier.oldLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
    CHECK(barrier.newLayout == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL);
    CHECK(barrier.srcQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED);
    CHECK(barrier.dstQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED);
    CHECK(barrier.image == reinterpret_cast<VkImage>(u64{ 7 }));
    CHECK(barrier.subresourceRange.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT);
    CHECK(barrier.subresourceRange.baseMipLevel == 0);
    CHECK(barrier.subresourceRange.levelCount == VK_REMAINING_MIP_LEVELS);
    CHECK(barrier.subresourceRange.baseArrayLayer == 0);
    CHECK(barrier.subresourceRange.layerCount == VK_REMAINING_ARRAY_LAYERS);
}

TEST_CASE("VulkanCommandList::EmitBarriers - a discarded image starts from an undefined layout", "[vulkan][commandlist]") {
    sBarrierCalls.clear();
    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    // The stages must stay the same, because the new use must still wait for the previous user of the memory.
    const ImageBarrier<VulkanImage> discard{
        .Image = { .Format = VK_FORMAT_D32_SFLOAT },
        .Before = { .Stages = PipelineStage::LateFragmentTests, .Access = AccessFlags::DepthStencilAttachmentWrite, .Layout = ImageLayout::Undefined },
        .After = { .Stages = PipelineStage::EarlyFragmentTests,
                   .Access = AccessFlags::DepthStencilAttachmentWrite,
                   .Layout = ImageLayout::DepthStencilAttachment },
    };

    VulkanCommandList list;
    list.EmitBarriers({ &discard, 1 }, {});

    REQUIRE(sBarrierCalls.size() == 1);
    REQUIRE(sBarrierCalls[0].Images.size() == 1);

    const VkImageMemoryBarrier2 &barrier = sBarrierCalls[0].Images[0];
    CHECK(barrier.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED);
    CHECK(barrier.newLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
    CHECK(barrier.srcStageMask == VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT);
    CHECK(barrier.srcAccessMask == VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
}

TEST_CASE("VulkanCommandList::EmitBarriers - the aspect comes from each image's format", "[vulkan][commandlist]") {
    sBarrierCalls.clear();
    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    std::vector<ImageBarrier<VulkanImage>> barriers = imageBarriers(3);
    barriers[0].Image.Format = VK_FORMAT_B8G8R8A8_SRGB;
    barriers[1].Image.Format = VK_FORMAT_D32_SFLOAT;
    barriers[2].Image.Format = VK_FORMAT_D32_SFLOAT_S8_UINT;

    VulkanCommandList list;
    list.EmitBarriers(barriers, {});

    REQUIRE(sBarrierCalls.size() == 1);
    REQUIRE(sBarrierCalls[0].Images.size() == 3);
    CHECK(sBarrierCalls[0].Images[0].subresourceRange.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT);
    CHECK(sBarrierCalls[0].Images[1].subresourceRange.aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT);
    CHECK(sBarrierCalls[0].Images[2].subresourceRange.aspectMask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
}

TEST_CASE("VulkanCommandList::EmitBarriers - a buffer barrier covers the whole buffer", "[vulkan][commandlist]") {
    sBarrierCalls.clear();
    const FunctionOverride pipelineBarrier(vkCmdPipelineBarrier2, &recordPipelineBarrier);

    const BufferBarrier<VulkanBuffer> toCpu{
        .Buffer = { .BufferHandle = reinterpret_cast<VkBuffer>(u64{ 9 }), .Size = 256 },
        .Before = { .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferWrite },
        .After = { .Stages = PipelineStage::Host, .Access = AccessFlags::HostRead },
    };

    VulkanCommandList list;
    list.EmitBarriers({}, { &toCpu, 1 });

    REQUIRE(sBarrierCalls.size() == 1);
    REQUIRE(sBarrierCalls[0].Buffers.size() == 1);

    const VkBufferMemoryBarrier2 &barrier = sBarrierCalls[0].Buffers[0];
    CHECK(barrier.sType == VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
    CHECK(barrier.pNext == nullptr);
    CHECK(barrier.srcStageMask == VK_PIPELINE_STAGE_2_COPY_BIT);
    CHECK(barrier.srcAccessMask == VK_ACCESS_2_TRANSFER_WRITE_BIT);
    CHECK(barrier.dstStageMask == VK_PIPELINE_STAGE_2_HOST_BIT);
    CHECK(barrier.dstAccessMask == VK_ACCESS_2_HOST_READ_BIT);
    CHECK(barrier.srcQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED);
    CHECK(barrier.dstQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED);
    CHECK(barrier.buffer == reinterpret_cast<VkBuffer>(u64{ 9 }));
    CHECK(barrier.offset == 0);
    CHECK(barrier.size == VK_WHOLE_SIZE);
}

TEST_CASE("VulkanCommandList - passes labels on when the driver takes them", "[vulkan][commandlist]") {
    sLabels.clear();
    const FunctionOverride begin(vkCmdBeginDebugUtilsLabelEXT, &recordBeginLabel);
    const FunctionOverride end(vkCmdEndDebugUtilsLabelEXT, &recordEndLabel);

    VulkanCommandList list;
    list.BeginLabel("Shadows");
    list.BeginLabel("Cascade");
    list.EndLabel();
    list.EndLabel();

    REQUIRE(sLabels == std::vector<std::string>{ "Shadows", "Cascade", "End", "End" });
}

TEST_CASE("VulkanCommandList - leaves labels out when the driver can't begin one", "[vulkan][commandlist]") {
    sLabels.clear();
    const FunctionOverride begin(vkCmdBeginDebugUtilsLabelEXT, PFN_vkCmdBeginDebugUtilsLabelEXT{ nullptr });

    // Ending a label that was never begun is invalid, so this must not reach the driver, even if the driver has the
    // function.
    const FunctionOverride end(vkCmdEndDebugUtilsLabelEXT, GENERATE(as<PFN_vkCmdEndDebugUtilsLabelEXT>{}, nullptr, &recordEndLabel));

    VulkanCommandList list;
    list.BeginLabel("Shadows");
    list.EndLabel();

    REQUIRE(sLabels.empty());
}
