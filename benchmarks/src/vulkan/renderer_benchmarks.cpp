// Measures what a frame costs with the Vulkan backend, without a window. Each row is measured with the profiler off and
// on, so that the difference shows what the profiler costs. A build without the profiler only has the first of the two.
//
// These benchmarks don't use BENCHMARK, because that only measures one time per run. A frame has two important times,
// one on the CPU and one on the GPU. The slowest 1% of the frames is also more important than the average. They
// therefore print their own table.

module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import glm;
import tests.support.profiler_session;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.jobs.job_system;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.shaders.shader_library;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;

namespace {

    using Clock = std::chrono::steady_clock;
    using Microseconds = std::chrono::duration<f32, std::micro>;

    using Graph = FrameGraph<VulkanBackend>;
    using Texture = FrameGraphTexture<VulkanBackend>;
    using Handle = FrameGraphHandle<Texture>;
    using PassContext = FrameGraphPassContext<VulkanBackend>;

    /** @brief `kFramesPerRound` is how many frames a row measures in each round, and `kWarmUpFrames` is how many it
     * draws before that. The rows take turns, so that all of them are affected equally if the clock speed changes. */
    constexpr u32 kFramesPerRound = 300;
    constexpr u32 kWarmUpFrames = 20;

    /** @brief The size is small, so that the GPU times show the cost of the passes and not of their pixels. */
    constexpr Extent2D kPassSize{ 256, 256 };

    /** @brief The times of all frames of one row, in microseconds. */
    struct FrameCosts final {
        std::vector<f32> Cpu;
        std::vector<f32> Gpu;
    };

    /** @brief What the driver has to do in addition to the drawing. */
    enum class Extras : u8 {
        /** @brief Nothing, as in a Release build. */
        None,

        /** @brief Store the names of objects and passes. */
        Names,

        /** @brief Store the names and validate every call, as in a Debug build. */
        Validation,
    };

    constexpr std::array kExtras{ Extras::None, Extras::Names, Extras::Validation };

    /** @brief Whether the profiler is on. Each row is measured once per value. */
#if VE_PROFILING
    constexpr std::array kMeasures{ false, true };
#else
    constexpr std::array kMeasures{ false };
#endif

    /** @brief Turns the profiler on or off. This does nothing in a build without the profiler. */
    void setMeasuring([[maybe_unused]] bool isOn) {
#if VE_PROFILING
        Profiler::SetEnabled(isOn);
#endif
    }

    [[nodiscard]] constexpr std::string_view toText(Extras extras) {
        switch (extras) {
            case Extras::None:
                return "plain";
            case Extras::Names:
                return "debug names";
            case Extras::Validation:
                return "validation";
        }

        return "";
    }

    /** @brief Returns how many rounds to measure. Validation makes frames many times slower, so it gets fewer rounds.
     */
    [[nodiscard]] constexpr u32 roundCount(Extras extras) {
        return Extras::Validation == extras ? 2 : 10;
    }

    [[nodiscard]] DeviceCreationInfo makeInfo(Extent2D size, Extras extras) {
        DeviceCreationInfo info{};
        info.FramebufferSize = size;
        info.Headless = true;
        info.WorkerCount = JobSystem::WorkerCount();
        info.ValidationSettings.Enabled = Extras::Validation == extras;
        info.EnableDebugNames = Extras::None != extras;
        info.Directories.Shaders = std::filesystem::path{ VULKYRIE_BENCHMARKS_DIRECTORY } / "assets" / "shaders";

        return info;
    }

    /** @brief Skips the benchmark if the machine can't run Vulkan.
     * @param status What the initialization of Vulkan returned. */
    void requireGpu(StatusCode status) {
        if (StatusCode::Successful != status) SKIP(std::format("Vulkan can't start here (status {}).", std::to_underlying(status)));
    }

    /** @brief Formats three columns: the median, the 99th percentile and the worst time. They contain dashes if there
     * are no times. */
    [[nodiscard]] std::string summarize(std::vector<f32> times) {
        if (times.empty()) return std::format("{:>10}{:>10}{:>10}", "-", "-", "-");

        std::ranges::sort(times);

        return std::format("{:>10.2f}{:>10.2f}{:>10.2f}", times[times.size() / 2], times[times.size() * 99 / 100], times.back());
    }

    void printHeader(std::string_view title) {
        std::println("\n{:<58}{:>30}{:>30}", title, "CPU, microseconds", "GPU, microseconds");
        std::println("{:<58}{:>10}{:>10}{:>10}{:>10}{:>10}{:>10}", "", "median", "99%", "worst", "median", "99%", "worst");
    }

    void printRow(std::string_view name, const FrameCosts &costs) {
        std::println("{:<58}{}{}", name, summarize(costs.Cpu), summarize(costs.Gpu));
    }

    /** @brief Measures whole frames on the GPU with its own two timestamps, independently of the profiler. */
    class GpuStopwatch final {
    public:
        explicit GpuStopwatch(VulkanContext &context)
            : mContext(context) {
            const VkQueryPoolCreateInfo queryInfo{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = 2 * VulkanBackend::kFramesInFlight,
                .pipelineStatistics = 0,
            };
            REQUIRE(VK_SUCCESS == vkCreateQueryPool(context.Device(), &queryInfo, nullptr, &mQueries));

            const VkCommandPoolCreateInfo poolInfo{
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .queueFamilyIndex = context.GraphicsQueue().FamilyIndex(),
            };
            REQUIRE(VK_SUCCESS == vkCreateCommandPool(context.Device(), &poolInfo, nullptr, &mPool));

            for (u32 slot = 0; slot < VulkanBackend::kFramesInFlight; ++slot) {
                mStarts[slot] = record(2 * slot, true);
                mStops[slot] = record(2 * slot + 1, false);
            }
        }

        VE_DELETE_MOVE_AND_COPY(GpuStopwatch);

        ~GpuStopwatch() {
            vkDestroyCommandPool(mContext.Device(), mPool, nullptr);
            vkDestroyQueryPool(mContext.Device(), mQueries, nullptr);
        }

        /** @brief Returns the list to submit before the frame of this slot. */
        [[nodiscard]] const VulkanCommandList *Start(u32 slot) const {
            return &mStarts[slot];
        }

        /** @brief Returns the list to submit after the frame of this slot. */
        [[nodiscard]] const VulkanCommandList *Stop(u32 slot) const {
            return &mStops[slot];
        }

        /** @brief Returns how long the last frame of this slot took on the GPU, in microseconds. The GPU must have
         * finished it. */
        [[nodiscard]] f32 Read(u32 slot) const {
            std::array<u64, 2> ticks{};
            REQUIRE(VK_SUCCESS ==
                    vkGetQueryPoolResults(mContext.Device(), mQueries, 2 * slot, 2, sizeof(ticks), ticks.data(), sizeof(u64), VK_QUERY_RESULT_64_BIT));

            return static_cast<f32>(static_cast<f64>(ticks[1] - ticks[0]) * mContext.GetVulkanDeviceCapabilities().Limits.TimestampPeriodNs / 1'000.0);
        }

    private:
        [[nodiscard]] VulkanCommandList record(u32 query, bool resets) const {
            auto list = VulkanCommandList::Create(&mContext, mPool, QueueType::Graphics);
            REQUIRE(list.has_value());

            const VkCommandBufferBeginInfo beginInfo{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .pNext = nullptr, .flags = 0, .pInheritanceInfo = nullptr
            };
            REQUIRE(VK_SUCCESS == vkBeginCommandBuffer(list->Handle(), &beginInfo));

            if (resets) vkCmdResetQueryPool(list->Handle(), mQueries, query, 2);

            vkCmdWriteTimestamp2(list->Handle(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, mQueries, query);
            REQUIRE(VK_SUCCESS == vkEndCommandBuffer(list->Handle()));

            return std::move(*list);
        }

        VulkanContext &mContext;
        VkQueryPool mQueries{ VK_NULL_HANDLE };
        VkCommandPool mPool{ VK_NULL_HANDLE };
        std::array<VulkanCommandList, VulkanBackend::kFramesInFlight> mStarts;
        std::array<VulkanCommandList, VulkanBackend::kFramesInFlight> mStops;
    };

    /** @brief The settings for one row of the frame graph table. */
    struct GraphSetup final {
        u32 PassCount{ 0 };
        bool InParallel{ false };
        bool Measures{ false };
    };

    /** @brief Draws frames with any number of passes, with the same steps in the same order as `RendererImpl::Render`.
     * Each pass draws a triangle over the result of the previous one. It must therefore wait for that pass, as most
     * passes of a real frame do. */
    class GraphRunner final {
    public:
        explicit GraphRunner(Extras extras)
            : Dev(makeInfo(kPassSize, extras)) {
            requireGpu(Dev.Context().Initialize());
            REQUIRE(StatusCode::Successful == Dev.GetShaderLibrary().Load(makeInfo(kPassSize, extras).Directories.Shaders));

            for (FrameContext<VulkanBackend> &frame : mFrames) {
                REQUIRE(StatusCode::Successful == frame.Initialize());
            }

            mStopwatch.emplace(Dev.Context());
            mTexture = Dev.GetTransientRegistry().Register(TextureDescriptor{
                .Extents = Extent3D{ kPassSize, 1 },
                .Format = Format::RGBA8Unorm,
                .Usage = TextureUsage::RenderTarget,
            });

            const ShaderEntry *vertex = Dev.GetShaderLibrary().Find("triangle.vertexMain");
            const ShaderEntry *fragment = Dev.GetShaderLibrary().Find("triangle.fragmentMain");
            REQUIRE((nullptr != vertex && nullptr != fragment));

            const auto pipeline =
                Dev.Pipelines().Get("BenchmarkPipeline",
                                    GraphicsPipelineDescriptor{
                                        .VertexShader = vertex->Key,
                                        .FragmentShader = fragment->Key,
                                        .RenderTargetLayout = { .ColorFormats = { Format::RGBA8Unorm }, .ColorCount = 1, .Samples = SampleCount::X1 },
                                    });
            REQUIRE(pipeline.has_value());
            mPipeline = *pipeline;
        }

        VE_DELETE_MOVE_AND_COPY(GraphRunner);

        ~GraphRunner() {
            Dev.WaitIdle();
            mGraph.Reset();
            setMeasuring(false);
        }

        /** @brief Draws and measures one round of a row.
         * @param setup What to draw.
         * @param costs Receives the times of each frame. The CPU time includes what the profiler does at the end of a
         * frame, but not waiting and submitting. */
        void RunRound(const GraphSetup &setup, FrameCosts &costs) {
            Dev.WaitIdle();
            setMeasuring(setup.Measures);

            for (u32 i = 0; i < kWarmUpFrames + kFramesPerRound; ++i) {
                const u32 slot = static_cast<u32>(mFrameIndex % VulkanBackend::kFramesInFlight);
                VulkanQueue &queue = Dev.GraphicsQueue();
                queue.WaitValue(mSlotTargets[slot]);

                // The first frames of a round read the times of the previous row, so they aren't stored.
                if (i >= kWarmUpFrames) costs.Gpu.push_back(mStopwatch->Read(slot));

                const Clock::time_point start = Clock::now();
                const std::span<const VulkanCommandList *const> lists = buildFrame(slot, setup);
                VE_PROFILE_END_FRAME();
                const Clock::duration time = Clock::now() - start;

                if (i >= kWarmUpFrames) costs.Cpu.push_back(Microseconds{ time }.count());

                mLists.assign(1, mStopwatch->Start(slot));
                mLists.append_range(lists);
                mLists.push_back(mStopwatch->Stop(slot));
                mSlotTargets[slot] = queue.Submit(mLists, {}, {});
                ++mFrameIndex;
            }

            requireTimes(setup);
        }

        Device<VulkanBackend> Dev;

    private:
        struct DrawData final {
            VulkanPipeline Pipeline;
        };

        /** @brief Fails if the profiler didn't measure every pass. Otherwise, a row could look fast because nothing was
         * measured. */
        static void requireTimes([[maybe_unused]] const GraphSetup &setup) {
#if VE_PROFILING
            if (!setup.Measures) return;

            for (usize pass = 0; pass < std::min<usize>(setup.PassCount, kPassNames.size()); ++pass) {
                const ProfileRow *row = Tests::FindRow(kPassNames[pass]);
                REQUIRE(nullptr != row);
                REQUIRE(setup.PassCount == kPassNames.size() * row->Calls);
                REQUIRE(row->Cpu.Count() > kFramesPerRound);
                REQUIRE(row->Gpu.Count() > kFramesPerRound);
                REQUIRE(row->Gpu.Latest() > 0.0F);
            }
#endif
        }

        /** @brief Builds, compiles and records one frame.
         * @returns The lists to submit. */
        [[nodiscard]] std::span<const VulkanCommandList *const> buildFrame(u32 slot, const GraphSetup &setup) {
            Dev.GetDeletionQueue().BeginSlot(slot);
#if VE_PROFILING
            Dev.GetPassTimer().BeginSlot(slot);
#endif
            Dev.Transients().ResetFrame();
            mGraph.Reset();

            FrameContext<VulkanBackend> &frame = mFrames[slot];
            frame.BeginFrame(mFrameIndex);

            Handle target;

            for (u32 pass = 0; pass < setup.PassCount; ++pass) {
                addPass(target, kPassNames[pass % kPassNames.size()], 0 == pass, setup.PassCount == pass + 1);
            }

            mGraph.Compile();

            if (!(setup.InParallel ? mGraph.RecordParallel(frame) : mGraph.Execute(frame))) FAIL("The frame wasn't drawn.");

            frame.EndFrame();

            return frame.Lists(QueueType::Graphics);
        }

        /** @brief Adds a pass that draws over the result of the previous pass. */
        void addPass(Handle &target, StaticString name, bool isFirst, bool isLast) {
            mGraph.AddPass<DrawData>(
                name,
                [&](Graph::Builder &builder, DrawData &data) {
                    if (isFirst) {
                        target = builder.AddColorAttachment(builder.Create<Texture>("Target", mTexture), { .ClearColor = glm::vec4(0.0F) });
                    } else {
                        target = builder.AddColorAttachment(target, { .Load = LoadOp::Load });
                    }

                    if (isLast) builder.MarkSideEffect();

                    data.Pipeline = mPipeline;
                },
                [](const DrawData &data, PassContext &context) {
                    context.Commands.BindPipeline(data.Pipeline);
                    context.Commands.Draw(3, 1, 0, 0);
                });
        }

        /** @brief The names of the passes. They are different, because the passes of a real frame also have different
         * names. */
        static constexpr std::array<StaticString, 10> kPassNames{
            "SelectObjects", "Depth", "HiZ", "LightGrid", "Lighting", "Transparent", "Bloom", "Tonemap", "DebugLines", "UI",
        };

        std::array<FrameContext<VulkanBackend>, VulkanBackend::kFramesInFlight> mFrames{
            FrameContext<VulkanBackend>{ Dev.Context(), 0, JobSystem::WorkerCount(), 0 },
            FrameContext<VulkanBackend>{ Dev.Context(), 1, JobSystem::WorkerCount(), 0 },
        };
        Graph mGraph{ Dev };
        std::optional<GpuStopwatch> mStopwatch;
        TransientTextureID mTexture{};
        VulkanPipeline mPipeline{};
        std::vector<const VulkanCommandList *> mLists;
        std::array<u64, VulkanBackend::kFramesInFlight> mSlotTargets{};
        u64 mFrameIndex{ 0 };
    };

    [[nodiscard]] constexpr std::string_view onOff(bool isOn) {
        return isOn ? "on" : "off";
    }

} // namespace

TEST_CASE("Vulkan renderer - what `Render` costs", "[vulkan][renderer]") {
    printHeader("Renderer::Render, the triangle at 1920x1080");

    for (const Extras extras : kExtras) {
        const Scope<Renderer> renderer = CreateVulkanRenderer(makeInfo(Extent2D{ 1920, 1080 }, extras));
        requireGpu(renderer->InitializeContext());

        std::array<FrameCosts, 2> costs;

        for (u32 round = 0; round < roundCount(extras); ++round) {
            for (const bool measures : kMeasures) {
                setMeasuring(measures);

                for (u32 i = 0; i < kWarmUpFrames + kFramesPerRound; ++i) {
                    // Wait first, so that `Render` doesn't have to. The measured time then only contains the work of
                    // the CPU.
                    renderer->WaitIdle();

                    const Clock::time_point start = Clock::now();
                    REQUIRE(FrameResult::Rendered == renderer->Render());
                    VE_PROFILE_END_FRAME();
                    const Clock::duration time = Clock::now() - start;

                    if (i >= kWarmUpFrames) costs[measures].Cpu.push_back(Microseconds{ time }.count());
                }
            }
        }

        setMeasuring(false);

        for (const bool measures : kMeasures) {
            printRow(std::format("{}, profiler {}", toText(extras), onOff(measures)), costs[measures]);
        }
    }
}

TEST_CASE("Vulkan renderer - what the passes of a frame cost", "[vulkan][renderer][framegraph]") {
    constexpr std::array kSetups{
        GraphSetup{ .PassCount = 10, .InParallel = false },
        GraphSetup{ .PassCount = 100, .InParallel = false },
        GraphSetup{ .PassCount = 100, .InParallel = true },
    };

    printHeader("Building and recording a frame of passes");

    for (const Extras extras : kExtras) {
        GraphRunner runner(extras);
        std::array<std::array<FrameCosts, 2>, kSetups.size()> costs;

        for (u32 round = 0; round < roundCount(extras); ++round) {
            for (usize i = 0; i < kSetups.size(); ++i) {
                for (const bool measures : kMeasures) {
                    GraphSetup setup = kSetups[i];
                    setup.Measures = measures;
                    runner.RunRound(setup, costs[i][measures]);
                }
            }
        }

        for (usize i = 0; i < kSetups.size(); ++i) {
            for (const bool measures : kMeasures) {
                printRow(std::format("{} passes, {}, {}, profiler {}",
                                     kSetups[i].PassCount,
                                     kSetups[i].InParallel ? "in parallel" : "one thread",
                                     toText(extras),
                                     onOff(measures)),
                         costs[i][measures]);
            }
        }
    }
}
