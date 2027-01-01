module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import glm;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.headless_renderer;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::HeadlessRenderer;
using Vulkyrie::Tests::kShaderCode;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    using Graph = FrameGraph<VulkanBackend>;
    using Texture = FrameGraphTexture<VulkanBackend>;
    using Handle = FrameGraphHandle<Texture>;
    using PassContext = FrameGraphPassContext<VulkanBackend>;

    constexpr u32 kWorkerCount = 4;

    constexpr ResourceUsage kCopySource{ .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferRead, .Layout = ImageLayout::TransferSource };
    constexpr ResourceUsage kCopyTarget{ .Stages = PipelineStage::Copy, .Access = AccessFlags::TransferWrite, .Layout = ImageLayout::TransferDestination };

    struct CopyData final {
        Handle Source;
        Handle Target;
    };

    struct DrawData final {
        VulkanPipeline Pipeline;
    };

    void copyTexture(const CopyData &data, PassContext &context) {
        const VulkanImage &source = context.Resources.Get(data.Source).Image();
        const VulkanImage &target = context.Resources.Get(data.Target).Image();
        const VkImageSubresourceLayers layers{ .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1 };
        const VkImageCopy2 region{
            .sType = VK_STRUCTURE_TYPE_IMAGE_COPY_2,
            .pNext = nullptr,
            .srcSubresource = layers,
            .srcOffset = {},
            .dstSubresource = layers,
            .dstOffset = {},
            .extent = { source.Extents.Width, source.Extents.Height, 1 },
        };
        const VkCopyImageInfo2 info{
            .sType = VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2,
            .pNext = nullptr,
            .srcImage = source.ImageHandle,
            .srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .dstImage = target.ImageHandle,
            .dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .regionCount = 1,
            .pRegions = &region,
        };

        vkCmdCopyImage2(context.Commands.Handle(), &info);
    }

    void drawTriangle(const DrawData &data, PassContext &context) {
        context.Commands.BindPipeline(data.Pipeline);
        context.Commands.Draw(3, 1, 0, 0);
    }

    /** @brief A device, two frames and a graph. Skips the test if the machine can't create a device. */
    class GraphTestDevice final {
    public:
        explicit GraphTestDevice() {
            const StatusCode status = Dev.Context().Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);

            for (FrameContext<VulkanBackend> &frame : mFrames) {
                REQUIRE(StatusCode::Successful == frame.Initialize());
            }

            mPipeline = createPipeline();
        }

        VE_DELETE_MOVE_AND_COPY(GraphTestDevice);

        ~GraphTestDevice() {
            Dev.WaitIdle();
            mGraph.Reset();
            Dev.Context().DestroyPipeline(mPipeline);
        }

        /** @brief Runs one frame.
         * @param addPasses Adds the passes of the frame to the graph.
         * @param inParallel Whether several threads record the frame into several lists. */
        void RunFrame(const std::function<void(Graph &)> &addPasses, bool inParallel = true) {
            const u32 slot = static_cast<u32>(mFrameIndex % VulkanBackend::kFramesInFlight);
            VulkanQueue &queue = Dev.GraphicsQueue();
            queue.WaitValue(mSlotTargets[slot]);

            // Wait a second time, as if a frame had been skipped after its wait. Validation must still find every error
            // after that.
            queue.WaitValue(mSlotTargets[slot]);

            Dev.GetDeletionQueue().BeginSlot(slot);
            Dev.Transients().ResetFrame();
            mGraph.Reset();

            FrameContext<VulkanBackend> &frame = mFrames[slot];
            frame.BeginFrame(mFrameIndex);
            addPasses(mGraph);
            mGraph.Compile();
            REQUIRE((inParallel ? mGraph.RecordParallel(frame) : mGraph.Execute(frame)));
            frame.EndFrame();

            mSlotTargets[slot] = queue.Submit(frame.Lists(QueueType::Graphics), {}, {});
            ++mFrameIndex;
        }

        /** @brief Registers a texture that can be rendered into and copied. */
        [[nodiscard]] TransientTextureID RegisterTexture(Extent2D size) {
            return Dev.GetTransientRegistry().Register(TextureDescriptor{
                .Extents = Extent3D{ size, 1 },
                .Format = Format::RGBA8Unorm,
                .Usage = TextureUsage::RenderTarget | TextureUsage::CopySrc | TextureUsage::CopyDst,
            });
        }

        /** @brief Adds three passes. The first one clears a texture, the second one copies it to another texture, and
         * the third one draws over the copy. */
        void AddClearCopyDraw(Graph &graph, TransientTextureID texture) {
            Handle cleared;
            Handle copied;

            graph.AddPass<CopyData>(
                "Clear",
                [&](Graph::Builder &builder, CopyData &) {
                    cleared = builder.AddColorAttachment(builder.Create<Texture>("Cleared", texture), { .ClearColor = glm::vec4(1.0F) });
                },
                [](const CopyData &, PassContext &) {});

            graph.AddPass<CopyData>(
                "Copy",
                [&](Graph::Builder &builder, CopyData &data) {
                    data.Source = builder.Read(cleared, kCopySource);
                    data.Target = builder.Create<Texture>("Copied", texture, kCopyTarget);
                    copied = data.Target;
                },
                &copyTexture);

            graph.AddPass<DrawData>(
                "Draw",
                [&](Graph::Builder &builder, DrawData &data) {
                    (void)builder.AddColorAttachment(copied, { .Load = LoadOp::Load });
                    data.Pipeline = mPipeline;
                    builder.MarkSideEffect();
                },
                &drawTriangle);
        }

        [[nodiscard]] u32 ErrorCount() const {
            return Dev.Context().ValidationErrorCount();
        }

        Device<VulkanBackend> Dev{ info() };

    private:
        [[nodiscard]] static DeviceCreationInfo info() {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.Headless = true;
            info.WorkerCount = kWorkerCount;
            info.ValidationSettings.Enabled = true;

            return info;
        }

        [[nodiscard]] VulkanPipeline createPipeline() {
            GraphicsPipelineDescriptor descriptor{};
            descriptor.VertexShader = { .SourceHash = 1, .ShaderStage = ShaderStage::Vertex, .ShaderTarget = ShaderTarget::SpirV };
            descriptor.FragmentShader = { .SourceHash = 1, .ShaderStage = ShaderStage::Fragment, .ShaderTarget = ShaderTarget::SpirV };
            descriptor.RenderTargetLayout.ColorFormats[0] = Format::RGBA8Unorm;
            descriptor.RenderTargetLayout.ColorCount = 1;

            VulkanContext &context = Dev.Context();
            const auto shader = [&context](ShaderStage stage, const char *entryPoint) {
                const auto created = context.CreateShaderModule(
                    entryPoint, ShaderBlob{ .Bytes = std::as_bytes(std::span{ kShaderCode }), .Stage = stage, .EntryPoint = entryPoint });
                REQUIRE(created.has_value());

                return *created;
            };

            const std::array modules{ shader(ShaderStage::Vertex, "vertexMain"), shader(ShaderStage::Fragment, "fragmentMain") };
            const auto pipeline = context.CreateGraphicsPipeline("TestPipeline", descriptor, modules);
            context.DestroyShaderModule(modules[0]);
            context.DestroyShaderModule(modules[1]);
            REQUIRE(pipeline.has_value());

            return *pipeline;
        }

        std::array<FrameContext<VulkanBackend>, VulkanBackend::kFramesInFlight> mFrames{
            FrameContext<VulkanBackend>{ Dev.Context(), 0, kWorkerCount, 0 },
            FrameContext<VulkanBackend>{ Dev.Context(), 1, kWorkerCount, 0 },
        };
        Graph mGraph{ Dev };
        VulkanPipeline mPipeline;
        std::array<u64, VulkanBackend::kFramesInFlight> mSlotTargets{};
        u64 mFrameIndex{ 0 };
    };

    /** @brief Passes barriers on to the driver, but changes some of them. */
    struct BarrierSaboteur final {
        /** @brief Changes one barrier.
         * @returns Whether to keep the barrier. */
        static inline bool (*sChange)(VkImageMemoryBarrier2 &){ nullptr };
        static inline PFN_vkCmdPipelineBarrier2 sDriver{ nullptr };
        static inline std::atomic<u32> sChanged{ 0 };

        static VKAPI_ATTR void VKAPI_CALL PipelineBarrier(VkCommandBuffer list, const VkDependencyInfo *info) {
            std::vector<VkImageMemoryBarrier2> kept;

            for (VkImageMemoryBarrier2 barrier : std::span{ info->pImageMemoryBarriers, info->imageMemoryBarrierCount }) {
                if (sChange(barrier)) kept.push_back(barrier);
            }

            VkDependencyInfo changed = *info;
            changed.imageMemoryBarrierCount = static_cast<u32>(kept.size());
            changed.pImageMemoryBarriers = kept.data();
            sDriver(list, &changed);
        }
    };

    /** @brief Counts what the driver allocates during a submit. The driver uses the allocator of the engine, so its
     * memory has the tag of the engine. */
    struct SubmitAllocations final {
        static inline PFN_vkQueueSubmit2 sDriver{ nullptr };
        static inline i64 sBytes{ 0 };

        static VKAPI_ATTR VkResult VKAPI_CALL Submit(VkQueue queue, u32 count, const VkSubmitInfo2 *infos, VkFence fence) {
            const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
            const VkResult result = sDriver(queue, count, infos, fence);
            sBytes += MemoryTracker::TotalAllocated(MemoryTag::Rendering) - before;

            return result;
        }
    };

    // Removes the barrier for the source of the copy. The copy then reads an image that the GPU is still rendering
    // into.
    bool dropCopySource(VkImageMemoryBarrier2 &barrier) {
        const bool drop = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL == barrier.newLayout;
        BarrierSaboteur::sChanged += drop;

        return !drop;
    }

    // Keeps the layouts of this barrier, but makes it wait for nothing. Only the validation of synchronization finds
    // that.
    bool copyWaitsForNothing(VkImageMemoryBarrier2 &barrier) {
        if (VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL == barrier.newLayout) {
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            barrier.srcAccessMask = VK_ACCESS_2_NONE;
            ++BarrierSaboteur::sChanged;
        }

        return true;
    }

    // Changes the barrier for an image that the previous frame used. Only validation across submits finds that.
    bool frameWaitsForNothing(VkImageMemoryBarrier2 &barrier) {
        if (VK_IMAGE_LAYOUT_UNDEFINED == barrier.oldLayout && VK_PIPELINE_STAGE_2_NONE != barrier.srcStageMask) {
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            barrier.srcAccessMask = VK_ACCESS_2_NONE;
            ++BarrierSaboteur::sChanged;
        }

        return true;
    }

} // namespace

TEST_CASE("FrameGraph on Vulkan - drawing, copying and drawing again needs no barrier that the graph left out", "[gpu][vulkan][framegraph]") {
    GraphTestDevice device;
    const TransientTextureID texture = device.RegisterTexture(Extent2D{ 64, 48 });

    for (u32 frame = 0; frame < 10; ++frame) {
        device.RunFrame([&](Graph &graph) { device.AddClearCopyDraw(graph, texture); });
    }

    device.Dev.WaitIdle();
    REQUIRE(device.ErrorCount() == 0);
    REQUIRE_FALSE(device.Dev.DeviceLost());

    // Every frame must use the same two images again.
    REQUIRE(device.Dev.Transients().GetStatistics().ImageCount == 2);
}

TEST_CASE("FrameGraph on Vulkan - validation notices each kind of missing barrier", "[gpu][vulkan][framegraph]") {
    BarrierSaboteur::sChange = GENERATE(&dropCopySource, &copyWaitsForNothing, &frameWaitsForNothing);
    BarrierSaboteur::sChanged = 0;

    GraphTestDevice device;
    const TransientTextureID texture = device.RegisterTexture(Extent2D{ 64, 48 });
    BarrierSaboteur::sDriver = vkCmdPipelineBarrier2;
    const FunctionOverride barrier(vkCmdPipelineBarrier2, &BarrierSaboteur::PipelineBarrier);

    // Record into a single list. With several lists, the second kind of mistake would only be found during the submit,
    // like the third one. The test then wouldn't show that the check also works while recording.
    for (u32 frame = 0; frame < 3; ++frame) {
        device.RunFrame([&](Graph &graph) { device.AddClearCopyDraw(graph, texture); }, false);
    }

    device.Dev.WaitIdle();
    REQUIRE(BarrierSaboteur::sChanged > 0);
    REQUIRE(device.ErrorCount() > 0);
}

TEST_CASE("FrameGraph on Vulkan - textures of different sizes can follow each other", "[gpu][vulkan][framegraph]") {
    GraphTestDevice device;
    const TransientTextureID large = device.RegisterTexture(Extent2D{ 256, 256 });
    const TransientTextureID small = device.RegisterTexture(Extent2D{ 32, 16 });

    // The first three passes don't need the large textures anymore when the other passes need the small ones.
    for (u32 frame = 0; frame < 5; ++frame) {
        device.RunFrame([&](Graph &graph) {
            device.AddClearCopyDraw(graph, large);
            device.AddClearCopyDraw(graph, small);
        });
    }

    device.Dev.WaitIdle();
    REQUIRE(device.ErrorCount() == 0);
    REQUIRE(device.Dev.Transients().GetStatistics().ImageCount == 4);
}

TEST_CASE("Headless renderer - only the driver's submit allocates in a frame without names and validation", "[gpu][vulkan][headless][alloc]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 }, { .Validation = false, .DebugNames = false });

    const auto renderFrames = [&renderer](u32 count) {
        for (u32 frame = 0; frame < count; ++frame) {
            REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
        }
    };

    renderFrames(10);

    SubmitAllocations::sDriver = vkQueueSubmit2;
    SubmitAllocations::sBytes = 0;
    const FunctionOverride submit(vkQueueSubmit2, &SubmitAllocations::Submit);
    const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
    renderFrames(100);
    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Rendering) - before == SubmitAllocations::sBytes);
}
