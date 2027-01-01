// Measures what a frame pays for transient resources from `TransientPool`. It uses `FrameGraphTexture`, as the renderer
// does, and not a synthetic resource type whose Acquire does nothing. A change to the way the pool finds a matching
// resource shows up here.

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

    // MockBackend isn't suitable here. Its command list writes down every command as text, which would hide the cost of
    // the graph.
    using Backend = RendererTests::MockParallelBackend;
    using Texture = FrameGraphTexture<Backend>;
    using TextureHandle = FrameGraphHandle<Texture>;

    /** @brief How many transient textures each frame declares. */
    constexpr u32 TRANSIENT_COUNT = 32;

    /** @brief How many different descriptors these textures have. They are used in turn, so the pool has to manage
     * several kinds of textures. */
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

    /** @brief Declares one frame: each of the first passes creates a transient texture, and the last pass reads all of
     * them, so that none is culled. */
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

        // Run one frame first, so that the arena, the arrays of the graph and the pool don't grow while they are
        // measured.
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
