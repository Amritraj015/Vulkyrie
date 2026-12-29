module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;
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

    /** @brief One call to `vkCmdPipelineBarrier2`, with copies of its arrays: the real ones are gone when it returns. */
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

    /** @brief Barriers for `count` images, whose handles are 1, 2, 3 and so on. */
    [[nodiscard]] std::vector<ImageBarrier<VulkanImage>> imageBarriers(usize count) {
        std::vector<ImageBarrier<VulkanImage>> barriers(count);

        for (usize i = 0; i < count; ++i) {
            barriers[i].Image.ImageHandle = reinterpret_cast<VkImage>(u64{ i + 1 });
            barriers[i].After = { .Stages = PipelineStage::FragmentShader, .Access = AccessFlags::ShaderSampledRead, .Layout = ImageLayout::ShaderReadOnly };
        }

        return barriers;
    }

    /** @brief Barriers for `count` buffers, whose handles are 1, 2, 3 and so on. */
    [[nodiscard]] std::vector<BufferBarrier<VulkanBuffer>> bufferBarriers(usize count) {
        std::vector<BufferBarrier<VulkanBuffer>> barriers(count);

        for (usize i = 0; i < count; ++i) {
            barriers[i].Buffer.BufferHandle = reinterpret_cast<VkBuffer>(u64{ i + 1 });
            barriers[i].After = { .Stages = PipelineStage::VertexShader, .Access = AccessFlags::ShaderStorageRead };
        }

        return barriers;
    }

    /** @brief How many image and buffer barriers each recorded call had. */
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

    // With a negative height, y is the bottom edge.
    const VkViewport &viewport = sViewportCalls[0].Viewports[0];
    CHECK(viewport.x == 10.0F);
    CHECK(viewport.y == 220.0F);
    CHECK(viewport.width == 300.0F);
    CHECK(viewport.height == -200.0F);
    CHECK(viewport.minDepth == 0.0F);
    CHECK(viewport.maxDepth == 1.0F);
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

        // Every barrier is sent once and in order, also across calls.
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

    // The stages stay: the new use still waits for whoever had the memory before.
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
