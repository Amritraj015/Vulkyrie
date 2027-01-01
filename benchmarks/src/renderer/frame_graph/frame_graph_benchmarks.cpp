#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>

import std;
import benchmarks.support.benchmark_support;
import vulkyrie.renderer.frame_graph.frame_graph;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.jobs.job_system;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.pipeline_cache;
import vulkyrie.renderer.common.shader_module_cache;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;

namespace {

    // MockBackend isn't suitable here, because these rows would then measure the mock and not the graph. It can't
    // record in parallel, so RecordParallel would behave like Execute, and its command list allocates a string for each
    // batch of barriers.
    using Backend = RendererTests::MockParallelBackend;

    /** @brief A resource type with a simple descriptor and callbacks that do almost nothing, so that a benchmark
     * measures the graph and not the backend. It reports its memory requirements, which the aliasing plan uses on a
     * backend that shares memory. */
    struct BenchTexture {
    public:
        struct Descriptor {
        public:
            u32 Width = 0;
            u32 Height = 0;
        };

        void Acquire(const Descriptor &, const TransientRequest &, const FrameGraphContext<Backend> &) {
        }

        void AppendBarrier(const ResourceBarrier &barrier, BarrierBatch<Backend> &batch) const {
            batch.ImageBarriers.push_back({ .Image = {}, .Before = barrier.Before, .After = barrier.After });
        }

        [[nodiscard]] ResourceMemoryRequirements GetMemoryRequirements(const Descriptor &descriptor, const Device<Backend> &device) const {
            (void)device;

            return ResourceMemoryRequirements{ .Size = static_cast<u64>(descriptor.Width) * descriptor.Height * 4, .Alignment = 256 };
        }
    };

    using BenchTextureHandle = FrameGraphHandle<BenchTexture>;

    // The aliasing plan only contains types that satisfy this concept. If the signature of the function doesn't match,
    // nothing fails to compile, and the plan silently leaves the resource out. This assert detects that.
    //
    // `Backend` doesn't share memory, so these rows don't contain the cost of the plan. To measure it, set
    // `kHasMemoryAliasing` to true.
    static_assert(HasMemoryRequirements<BenchTexture, Backend>, "BenchTexture must be able to feed the aliasing planner.");

    static_assert(HasAppendBarrier<BenchTexture, Backend>, "BenchTexture must add its barriers, or the execute benchmarks stop measuring them.");

    /** @brief The device and the frame that a graph needs to run. They aren't measured themselves, because this backend
     * does no work. */
    struct BenchDevice {
    public:
        DeviceCreationInfo Info{
            .ApplicationInfo = { "FrameGraphBenchmarks", { 1, 0, 0 } },
            .MaxBuffers = 64,
            .MaxTransientBuffers = 64,
            .MaxTextures = 16,
            .MaxTransientTextures = 16,
        };
        Device<Backend> Dev{ Info };

        // One command list per worker, so that RecordParallel divides the graph among all of them.
        FrameContext<Backend> Frame{ Dev.Context(), 0, JobSystem::WorkerCount(), 0 };
        FrameGraphContext<Backend> Context{ Dev, Frame };

        BenchDevice() {
            REQUIRE(Frame.Initialize() == StatusCode::Successful);
            Frame.BeginFrame(0);
        }
    };

    /** @brief The data of a pass that does a fixed amount of work. The body of a pass is a function pointer and can't
     * capture anything, so the pass data contains the sum that it adds its result to. */
    struct WorkPassData {
    public:
        BenchTextureHandle Output;
        u64 *Sink = nullptr;
        u32 Pass = 0;
    };

    /** @brief The data of a pass that only shows that it ran. */
    struct SinkPassData {
    public:
        u64 *Sink = nullptr;
    };

    /** @brief The body of a pass that does a fixed amount of work. All passes use this function, so they all have the
     * same function pointer. */
    void RunBusyWork(const WorkPassData &data, FrameGraphPassContext<Backend> &) {
        *data.Sink += Bench::BusyWork(data.Pass, Bench::TINY_WORK);
    }

    /** @brief The smallest possible body. It only shows that the pass ran, so that the benchmark measures what calling
     * it costs. */
    template <typename TPassData> void BumpSink(const TPassData &data, FrameGraphPassContext<Backend> &) {
        ++*data.Sink;
    }

    /** @brief How many passes the synthetic graph has. This matches the graph with 40 passes and 60 resources that the
     * renderer plan uses as its reference. */
    constexpr u32 PASS_COUNT = 40;

    /** @brief How many earlier textures each pass reads. */
    constexpr u32 READS_PER_PASS = 2;

    /** @brief How a pass draws into the texture it creates. */
    constexpr ResourceUsage RENDER_TARGET{ .Stages = PipelineStage::ColorAttachmentOutput,
                                           .Access = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite,
                                           .Layout = ImageLayout::ColorAttachment };

    /** @brief How a pass samples an earlier pass's texture. */
    constexpr ResourceUsage SAMPLED{ .Stages = PipelineStage::FragmentShader, .Access = AccessFlags::ShaderSampledRead, .Layout = ImageLayout::ShaderReadOnly };

    /** @brief Returns a configuration that reserves enough memory for a graph of this size. The engine normally runs in
     * a state in which the graph doesn't allocate anymore. With this configuration, every benchmark measures that
     * state, and not how the arena and the arrays grow.
     * @param passCount How many passes the graph will have. */
    [[nodiscard]] FrameGraphConfig ConfigFor(u32 passCount) {
        return FrameGraphConfig{ .ExpectedPasses = passCount + 8, .ExpectedResources = (passCount + 8) * 2, .InitialArenaBytes = 128 * 1024 };
    }

    /** @brief Declares a synthetic graph. Each pass creates a texture and reads a few earlier ones. The last pass has a
     * side effect, so that no pass before it is culled.
     * @param graph The graph to fill.
     * @param sink The sum that the pass bodies add their results to, so that the compiler doesn't remove their work.
     * @param passCount How many passes create a texture.
     * @param writeUsage How each pass uses the texture it creates. Without usages, the graph plans no barriers.
     * @param readUsage How each pass uses the textures it reads. */
    void DeclareSyntheticGraph(
        FrameGraph<Backend> &graph, u64 &sink, u32 passCount = PASS_COUNT, const ResourceUsage &writeUsage = {}, const ResourceUsage &readUsage = {}) {
        std::vector<BenchTextureHandle> outputs;
        outputs.reserve(passCount);

        for (u32 pass = 0; pass < passCount; ++pass) {
            graph.AddPass<WorkPassData>(
                "Pass",
                [&outputs, &sink, &writeUsage, &readUsage, pass](FrameGraph<Backend>::Builder &builder, WorkPassData &data) {
                    for (u32 read = 0; read < READS_PER_PASS && read < pass; ++read) {
                        (void)builder.Read(outputs[pass - read - 1], readUsage);
                    }

                    data.Output = builder.Create<BenchTexture>("Target", BenchTexture::Descriptor{ 1920, 1080 }, writeUsage);
                    data.Sink = &sink;
                    data.Pass = pass;
                    outputs.push_back(data.Output);
                },
                &RunBusyWork);
        }

        graph.AddPass<SinkPassData>(
            "Present",
            [&outputs, &sink, &readUsage](FrameGraph<Backend>::Builder &builder, SinkPassData &data) {
                (void)builder.Read(outputs.back(), readUsage);
                data.Sink = &sink;
                builder.MarkSideEffect();
            },
            &BumpSink<SinkPassData>);
    }

    /** @brief The data of a pass that looks up every resource that it uses, as a real pass does before it binds them.
     */
    struct LookupPassData {
    public:
        std::array<BenchTextureHandle, READS_PER_PASS + 1> Textures;
        u64 *Sink = nullptr;
    };

    /** @brief Declares passes that create a texture, sample earlier ones, and look up all of them while recording.
     * @param graph The graph to fill.
     * @param sink The sum that the pass bodies add their results to, so that the compiler doesn't remove the lookups.
     */
    void DeclareLookupGraph(FrameGraph<Backend> &graph, u64 &sink) {
        std::array<BenchTextureHandle, READS_PER_PASS> previous{};

        for (u32 pass = 0; pass < PASS_COUNT; ++pass) {
            graph.AddPass<LookupPassData>(
                "Lookup",
                [&](FrameGraph<Backend>::Builder &builder, LookupPassData &data) {
                    data.Textures.fill(builder.Create<BenchTexture>("Target", BenchTexture::Descriptor{ 1920, 1080 }, RENDER_TARGET));
                    data.Sink = &sink;

                    for (u32 read = 0; read < std::min(pass, READS_PER_PASS); ++read) {
                        data.Textures[read + 1] = builder.Read(previous[read], SAMPLED);
                    }

                    previous[pass % READS_PER_PASS] = data.Textures[0];
                    builder.MarkSideEffect();
                },
                [](const LookupPassData &data, FrameGraphPassContext<Backend> &context) {
                    for (const BenchTextureHandle texture : data.Textures) {
                        *data.Sink += reinterpret_cast<std::uintptr_t>(&context.Resources.Get(texture));
                    }
                });
        }
    }

    /** @brief Declares a graph in which only half of the passes affect the result. Culling then has real work to do.
     * @param graph The graph to fill.
     * @param sink The sum that the pass bodies add their results to.
     * @param passCount How many of the passes are needed. The graph gets the same number of passes that nothing uses.
     */
    void DeclareHalfDeadGraph(FrameGraph<Backend> &graph, u64 &sink, u32 passCount = PASS_COUNT) {
        std::vector<BenchTextureHandle> live;
        live.reserve(passCount);

        for (u32 pass = 0; pass < passCount; ++pass) {
            graph.AddPass<WorkPassData>(
                "Live",
                [&live, &sink, pass](FrameGraph<Backend>::Builder &builder, WorkPassData &data) {
                    if (pass > 0) {
                        (void)builder.Read(live[pass - 1]);
                    }

                    data.Output = builder.Create<BenchTexture>("Live", BenchTexture::Descriptor{ 512, 512 });
                    data.Sink = &sink;
                    live.push_back(data.Output);
                },
                &BumpSink<WorkPassData>);

            graph.AddPass<WorkPassData>(
                "Dead",
                [&sink](FrameGraph<Backend>::Builder &builder, WorkPassData &data) {
                    data.Output = builder.Create<BenchTexture>("Dead", BenchTexture::Descriptor{ 512, 512 });
                    data.Sink = &sink;
                },
                &BumpSink<WorkPassData>);
        }

        graph.AddPass<SinkPassData>(
            "Present",
            [&live, &sink](FrameGraph<Backend>::Builder &builder, SinkPassData &data) {
                (void)builder.Read(live.back());
                data.Sink = &sink;
                builder.MarkSideEffect();
            },
            &BumpSink<SinkPassData>);
    }

    /** @brief Creates graphs that are declared but not compiled, so that `Compile` can be measured on its own.
     *
     * A graph can only be compiled once after it was declared. Any further call returns immediately, so calling
     * `Compile` in a loop on the same graph would measure nothing. Each measured run therefore needs its own graph, and
     * this function declares all of them before the measurement starts.
     *
     * Create as many graphs as `Chronometer::runs()` returns. Catch2 only does a few runs for an operation that takes
     * this long, so there are never many graphs.
     *
     * @param count How many graphs to create, which is the number of measured runs in a sample.
     * @param passCount How many passes each graph will have. This determines how much memory is reserved.
     * @param declare Called as `declare(graph, sink)` to fill each graph.
     * @param sink The sum that the pass bodies add their results to.
     * @param device The device that the graphs use.
     * @returns One graph for each measured run. */
    template <typename TDeclare>
    [[nodiscard]] std::vector<Scope<FrameGraph<Backend>>> DeclaredGraphPool(u32 count, u32 passCount, TDeclare &&declare, u64 &sink, Device<Backend> &device) {
        std::vector<Scope<FrameGraph<Backend>>> pool;
        pool.reserve(count);

        for (u32 i = 0; i < count; ++i) {
            Scope<FrameGraph<Backend>> graph = CreateScope<FrameGraph<Backend>>(device, ConfigFor(passCount));
            declare(*graph, sink);
            pool.push_back(std::move(graph));
        }

        return pool;
    }

    /** @brief Measures a complete cycle of declaring, compiling and resetting a graph of this size. The engine does all
     * three in each frame.
     * @param meter The chronometer of the benchmark.
     * @param passCount How many passes create a texture. */
    void MeasureFullFrameCycle(Catch::Benchmark::Chronometer meter, u32 passCount) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, ConfigFor(passCount) };
        u64 sink = 0;

        // Run one frame first, so that the arena and the arrays of the graph are as large as they will ever be. The
        // engine normally runs in this state.
        DeclareSyntheticGraph(graph, sink, passCount);
        graph.Compile();
        graph.Reset();

        meter.measure([&graph, &sink, &device, passCount] {
            DeclareSyntheticGraph(graph, sink, passCount);
            graph.Compile();

            // Read this before the reset, because resetting also clears the execution order.
            const size_t ordered = graph.GetExecutionOrder().size();
            graph.Reset();

            return ordered;
        });
    }

    /** @brief Measures only `Compile` for a graph of this size. Each run has its own graph.
     * @param meter The chronometer of the benchmark.
     * @param passCount How many passes create a texture. */
    void MeasureCompileOnly(Catch::Benchmark::Chronometer meter, u32 passCount) {
        u64 sink = 0;

        BenchDevice device;

        std::vector<Scope<FrameGraph<Backend>>> pool = DeclaredGraphPool(
            static_cast<u32>(meter.runs()),
            passCount,
            [passCount](FrameGraph<Backend> &graph, u64 &s) { DeclareSyntheticGraph(graph, s, passCount); },
            sink,
            device.Dev);

        meter.measure([&pool, &device](int run) {
            FrameGraph<Backend> &graph = *pool[static_cast<size_t>(run)];
            graph.Compile();

            return graph.GetExecutionOrder().size();
        });
    }

} // namespace

TEST_CASE("Frame graph construction", "[framegraph]") {
    BENCHMARK_ADVANCED("Declare 41 passes into a warm graph")(Catch::Benchmark::Chronometer meter) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 64 * 1024 } };
        u64 sink = 0;

        // Run one frame first, so that the arena and the arrays of the graph are as large as they will ever be. The
        // engine normally runs in this state.
        DeclareSyntheticGraph(graph, sink);
        graph.Compile();
        graph.Reset();

        meter.measure([&graph, &sink] {
            DeclareSyntheticGraph(graph, sink);
            graph.Reset();
            return sink;
        });
    };

    BENCHMARK_ADVANCED("Declare 41 passes into a fresh graph")(Catch::Benchmark::Chronometer meter) {
        // For comparison, this graph starts without any reserved memory, so its arrays and its arena grow while it is
        // measured. The device is created outside of the measured function, so that it isn't part of the result.
        BenchDevice device;

        meter.measure([&device] {
            FrameGraph<Backend> graph{ device.Dev };
            u64 sink = 0;
            DeclareSyntheticGraph(graph, sink);
            return sink + graph.GetPassCount();
        });
    };
}

TEST_CASE("Frame graph compilation", "[framegraph]") {
    BENCHMARK_ADVANCED("Compile 41 passes / 41 resources")(Catch::Benchmark::Chronometer meter) {
        u64 sink = 0;

        // One new graph for each run. DeclaredGraphPool explains why a graph can't be used twice.
        BenchDevice device;

        std::vector<Scope<FrameGraph<Backend>>> pool = DeclaredGraphPool(
            static_cast<u32>(meter.runs()), PASS_COUNT, [](FrameGraph<Backend> &graph, u64 &s) { DeclareSyntheticGraph(graph, s); }, sink, device.Dev);

        meter.measure([&pool, &device](int run) {
            FrameGraph<Backend> &graph = *pool[static_cast<size_t>(run)];
            graph.Compile();

            return graph.GetExecutionOrder().size();
        });
    };

    BENCHMARK_ADVANCED("Compile 41 passes / 41 resources, with usages")(Catch::Benchmark::Chronometer meter) {
        u64 sink = 0;

        BenchDevice device;

        std::vector<Scope<FrameGraph<Backend>>> pool = DeclaredGraphPool(
            static_cast<u32>(meter.runs()),
            PASS_COUNT,
            [](FrameGraph<Backend> &graph, u64 &s) { DeclareSyntheticGraph(graph, s, PASS_COUNT, RENDER_TARGET, SAMPLED); },
            sink,
            device.Dev);

        meter.measure([&pool, &device](int run) {
            FrameGraph<Backend> &graph = *pool[static_cast<size_t>(run)];
            graph.Compile();

            return graph.GetExecutionOrder().size();
        });
    };

    BENCHMARK_ADVANCED("Declare + compile a full frame")(Catch::Benchmark::Chronometer meter) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 64 * 1024 } };
        u64 sink = 0;

        DeclareSyntheticGraph(graph, sink);
        graph.Compile();
        graph.Reset();

        meter.measure([&graph, &sink, &device] {
            DeclareSyntheticGraph(graph, sink);
            graph.Compile();
            const size_t ordered = graph.GetExecutionOrder().size();
            graph.Reset();
            return ordered;
        });
    };
}

TEST_CASE("Frame graph execution", "[framegraph]") {
    BENCHMARK_ADVANCED("Execute 41 passes (serial, fused)")(Catch::Benchmark::Chronometer meter) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 64 * 1024 } };
        u64 sink = 0;

        DeclareSyntheticGraph(graph, sink);
        graph.Compile();

        meter.measure([&graph, &sink, &device] { return graph.Execute(device.Frame) ? sink : 0; });
    };

    BENCHMARK_ADVANCED("Execute 41 passes, with usages")(Catch::Benchmark::Chronometer meter) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 64 * 1024 } };
        u64 sink = 0;

        DeclareSyntheticGraph(graph, sink, PASS_COUNT, RENDER_TARGET, SAMPLED);
        graph.Compile();

        meter.measure([&graph, &sink, &device] { return graph.Execute(device.Frame) ? sink : 0; });
    };

    BENCHMARK_ADVANCED("Execute 40 passes that look up 3 resources each")(Catch::Benchmark::Chronometer meter) {
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev };
        u64 sink = 0;
        DeclareLookupGraph(graph, sink);
        graph.Compile();

        meter.measure([&graph, &device, &sink] { return graph.Execute(device.Frame) ? sink : 0; });
    };

    BENCHMARK_ADVANCED("RecordParallel 41 passes")(Catch::Benchmark::Chronometer meter) {
        // The pass bodies do very little work here, so this row mostly shows what distributing the passes among the
        // threads costs, and not how much faster the recording becomes.
        BenchDevice device;
        FrameGraph<Backend> graph{ device.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 64 * 1024 } };
        alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> sink{ 0 };

        std::vector<BenchTextureHandle> outputs;
        outputs.reserve(PASS_COUNT);

        // Several bodies run at the same time, so they add their results to an atomic. They reach it through the pass
        // data, like all other bodies.
        struct AtomicPassData {
            BenchTextureHandle Output;
            std::atomic<u64> *Sink = nullptr;
            u32 Pass = 0;
        };

        for (u32 pass = 0; pass < PASS_COUNT; ++pass) {
            graph.AddPass<AtomicPassData>(
                "Pass",
                [&outputs, &sink, pass](FrameGraph<Backend>::Builder &builder, AtomicPassData &data) {
                    for (u32 read = 0; read < READS_PER_PASS && read < pass; ++read) {
                        (void)builder.Read(outputs[pass - read - 1]);
                    }

                    data.Output = builder.Create<BenchTexture>("Target", BenchTexture::Descriptor{ 1920, 1080 });
                    data.Sink = &sink;
                    data.Pass = pass;
                    outputs.push_back(data.Output);
                },
                [](const AtomicPassData &data, FrameGraphPassContext<Backend> &) {
                    data.Sink->fetch_add(Bench::BusyWork(data.Pass, Bench::SMALL_WORK), std::memory_order_relaxed);
                });
        }

        graph.AddPass<AtomicPassData>(
            "Present",
            [&outputs, &sink](FrameGraph<Backend>::Builder &builder, AtomicPassData &data) {
                (void)builder.Read(outputs.back());
                data.Sink = &sink;
                builder.MarkSideEffect();
            },
            [](const AtomicPassData &data, FrameGraphPassContext<Backend> &) { data.Sink->fetch_add(1, std::memory_order_relaxed); });

        graph.Compile();

        meter.measure([&graph, &sink, &device] { return graph.RecordParallel(device.Frame) ? sink.load(std::memory_order_relaxed) : 0; });
    };
}

TEST_CASE("Frame graph culling", "[framegraph]") {
    BENCHMARK_ADVANCED("Compile a graph that is half dead")(Catch::Benchmark::Chronometer meter) {
        u64 sink = 0;

        // The graph has PASS_COUNT passes that are needed and the same number that aren't, so reserve memory for twice
        // as many.
        BenchDevice device;

        std::vector<Scope<FrameGraph<Backend>>> pool = DeclaredGraphPool(
            static_cast<u32>(meter.runs()), PASS_COUNT * 2, [](FrameGraph<Backend> &graph, u64 &s) { DeclareHalfDeadGraph(graph, s); }, sink, device.Dev);

        meter.measure([&pool, &device](int run) {
            FrameGraph<Backend> &graph = *pool[static_cast<size_t>(run)];
            graph.Compile();

            return graph.GetExecutionOrder().size();
        });
    };
}

TEST_CASE("Frame graph scaling", "[framegraph]") {
    // Shows how the cost grows for the graph sizes that a real scene is expected to have. "Full frame cycle" measures
    // everything that a frame pays for: declaring, compiling and resetting the graph. Use it to detect regressions.
    // "Compile only" shows how much of that is compiling.
    //
    // These rows don't contain the cost of the aliasing plan, because `Backend` doesn't share memory. With a plan, the
    // cost of Compile grows faster than linearly, because each resource is compared with the ones that already have a
    // place. `[framegraph-large]` shows that more clearly, because its graphs are larger than any real one.

    BENCHMARK_ADVANCED("Full frame cycle - 60 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 60);
    };

    BENCHMARK_ADVANCED("Full frame cycle - 80 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 80);
    };

    BENCHMARK_ADVANCED("Full frame cycle - 100 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 100);
    };

    BENCHMARK_ADVANCED("Compile only - 60 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 60);
    };

    BENCHMARK_ADVANCED("Compile only - 80 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 80);
    };

    BENCHMARK_ADVANCED("Compile only - 100 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 100);
    };
}

// The tag `[.]` hides this test case, so it only runs with `benchmarks "[framegraph-large]"`. Its graphs are much
// larger than any real scene needs, and it takes about four times as long as all other frame graph benchmarks together.
//
// It shows how the cost grows with the size of the graph. Don't use its results to detect regressions. Declaring and
// resetting grow linearly. If the backend shares memory, the cost of Compile grows roughly with n^1.7, because almost
// all of it is then the aliasing plan.
TEST_CASE("Frame graph scaling at large graph sizes", "[.][framegraph-large]") {
    BENCHMARK_ADVANCED("Full frame cycle - 200 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 200);
    };

    BENCHMARK_ADVANCED("Full frame cycle - 400 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 400);
    };

    BENCHMARK_ADVANCED("Full frame cycle - 600 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureFullFrameCycle(meter, 600);
    };

    BENCHMARK_ADVANCED("Compile only - 200 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 200);
    };

    BENCHMARK_ADVANCED("Compile only - 400 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 400);
    };

    BENCHMARK_ADVANCED("Compile only - 600 passes")(Catch::Benchmark::Chronometer meter) {
        MeasureCompileOnly(meter, 600);
    };
}
