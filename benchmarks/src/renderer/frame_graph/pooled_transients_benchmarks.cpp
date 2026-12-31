// Measures what a frame actually pays for transients that come from `TransientPool` - the path
// `FrameGraphTexture` takes, rather than a synthetic resource type with a no-op Acquire. This is the row that
// moves when descriptor identity moves.

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>

import std;
import benchmarks.support.benchmark_support;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import tests.support.mock_backend;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.memory.allocators.arena_allocator;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.frame_context;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;

namespace {

    // Not MockBackend: its command list writes every command down as text, which would hide what the graph costs.
    using Backend = RendererTests::MockParallelBackend;
    using Texture = FrameGraphTexture<Backend>;
    using TextureHandle = FrameGraphHandle<Texture>;

    /** @brief Transients declared per frame. */
    constexpr u32 TRANSIENT_COUNT = 32;

    /** @brief Distinct descriptors they are drawn from, cycled, so the pool has several buckets to serve. */
    constexpr u32 DESCRIPTOR_COUNT = 4;

    struct ProduceData {
    public:
        TextureHandle Output;
    };

    struct ConsumeData {
    public:
        u32 Unused = 0;
    };

    struct PooledFixture final {
    public:
        DeviceCreationInfo Info{
            .ApplicationInfo = { "PooledTransientsBenchmarks", { 1, 0, 0 } },
            .MaxBuffers = 256,
            .MaxTransientBuffers = 256,
            .MaxTextures = 16,
            .MaxTransientTextures = 16,
        };
        Device<Backend> Dev{ Info };
        FrameContext<Backend> Frame{ Dev.Context(), 0, 1, 0 };
        FrameGraphContext<Backend> Context{ Dev, Frame };

        std::vector<TransientTextureID> Ids;

        PooledFixture() {
            REQUIRE(Frame.Initialize() == StatusCode::Successful);
            Frame.BeginFrame(0);

            for (u32 i = 0; i < DESCRIPTOR_COUNT; ++i) {
                const u32 size = 256U + (i * 128U);

                Ids.push_back(Dev.GetTransientRegistry().Register(TextureDescriptor{ .Extents = Extent3D{ size, size, 1 }, .Format = Format::RGBA8Unorm }));
            }
        }
    };

    /** @brief Declares one frame: N producers each taking a transient, and one consumer reading them all so
     * nothing is culled. */
    void DeclareFrame(FrameGraph<Backend> &graph, PooledFixture &fixture) {
        std::vector<TextureHandle> outputs;
        outputs.reserve(TRANSIENT_COUNT);

        for (u32 i = 0; i < TRANSIENT_COUNT; ++i) {
            const TransientTextureID id = fixture.Ids[i % DESCRIPTOR_COUNT];

            const ProduceData &data = graph.AddPass<ProduceData>(
                "Produce",
                [id](FrameGraph<Backend>::Builder &builder, ProduceData &d) { d.Output = builder.Create<Texture>("Transient", id); },
                [](const ProduceData &, FrameGraphPassContext<Backend> &) {});

            outputs.push_back(data.Output);
        }

        graph.AddPass<ConsumeData>(
            "Consume",
            [&outputs](FrameGraph<Backend>::Builder &builder, ConsumeData &) {
                for (const TextureHandle handle : outputs) {
                    (void)builder.Read(handle);
                }

                builder.MarkSideEffect();
            },
            [](const ConsumeData &, FrameGraphPassContext<Backend> &) {});
    }

} // namespace

TEST_CASE("Frame graph pooled transients", "[framegraph][pool]") {
    BENCHMARK_ADVANCED("Full frame, 32 pooled transients")(Catch::Benchmark::Chronometer meter) {
        PooledFixture fixture;
        FrameGraph<Backend> graph{ fixture.Dev, FrameGraphConfig{ .ExpectedPasses = 64, .ExpectedResources = 128, .InitialArenaBytes = 128 * 1024 } };

        // Warm-up frame so the arena, the node arrays and the pool all reach their steady state first.
        fixture.Dev.Transients().ResetFrame();
        DeclareFrame(graph, fixture);
        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));
        graph.Reset();

        meter.measure([&graph, &fixture] {
            fixture.Dev.Transients().ResetFrame();
            DeclareFrame(graph, fixture);
            graph.Compile();

            const size_t ordered = graph.Execute(fixture.Frame) ? graph.GetExecutionOrder().size() : 0;
            graph.Reset();

            return ordered;
        });
    };
}
