#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import glm;
import vulkyrie;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.support.mock_backend;

using namespace Vulkyrie;
using namespace Vulkyrie::FrameGraphTests;

namespace {

    using Texture = FrameGraphTexture<Backend>;
    using Buffer = FrameGraphBuffer<Backend>;
    using TargetHandle = FrameGraphHandle<Texture>;
    using ScratchHandle = FrameGraphHandle<Buffer>;

    constexpr TextureDescriptor TARGET_DESCRIPTOR{ .Extents = Extent3D{ 1920, 1080, 1 }, .Format = Format::RGBA8Unorm };

    constexpr BufferDescriptor SCRATCH_DESCRIPTOR{ .Size = 4096, .Usage = BufferUsage::Storage };

    constexpr ResourceUsage FILLED{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite };
    constexpr ResourceUsage DRAWN_FROM{ .Stages = PipelineStage::DrawIndirect, .Access = AccessFlags::IndirectCommandRead };

    /** @brief A graph with the two descriptors that these tests use. They are registered once, as the renderer does
     * when it starts, and each frame then only uses their ids. */
    template <RendererBackend B> struct ResourceFixtureFor final : GraphFixtureFor<B> {
        TransientTextureID Target = this->Dev.GetTransientRegistry().Register(TARGET_DESCRIPTOR);
        TransientBufferID Scratch = this->Dev.GetTransientRegistry().Register(SCRATCH_DESCRIPTOR);
    };

    using ResourceFixture = ResourceFixtureFor<Backend>;

    /** @brief The same with a backend that shares memory. Its graphs can only be compiled. `FrameGraphTexture` and
     * `FrameGraphBuffer` can't be placed in shared memory yet and assert if they are acquired. */
    using AliasingResourceFixture = ResourceFixtureFor<AliasingBackend>;

    using AliasedTexture = FrameGraphTexture<AliasingBackend>;
    using AliasedBuffer = FrameGraphBuffer<AliasingBackend>;
    using AliasedTargetHandle = FrameGraphHandle<AliasedTexture>;
    using AliasedScratchHandle = FrameGraphHandle<AliasedBuffer>;

} // namespace

static_assert(FrameGraphResourceType<Texture, Backend>, "FrameGraphTexture must satisfy the resource concept.");
static_assert(FrameGraphResourceType<Buffer, Backend>, "FrameGraphBuffer must satisfy the resource concept.");
static_assert(HasPlacedAcquire<Texture, Backend>, "FrameGraphTexture takes the placed Acquire so it can honour a plan where one exists.");
static_assert(HasMemoryRequirements<Texture, Backend>, "FrameGraphTexture reports memory requirements so the aliasing plan can size it.");
static_assert(HasMemoryRequirements<Buffer, Backend>, "FrameGraphBuffer reports memory requirements so the aliasing plan can size it.");
static_assert(HasAppendBarrier<Texture, Backend>, "FrameGraphTexture must add its own barriers, or they are lost.");
static_assert(HasAppendBarrier<Buffer, Backend>, "FrameGraphBuffer must add its own barriers, or they are lost.");
static_assert(HasImage<Texture, Backend>, "A pass must be able to draw into a FrameGraphTexture.");
static_assert(!HasImage<Buffer, Backend>, "A pass can't draw into a buffer.");

// ===========================================================================================
// The frame graph and the transient pool are one system
// ===========================================================================================

TEST_CASE("FrameGraphTexture - Disjoint lifetimes share one pooled image", "[framegraph][transientpool][resources]") {
    // This tests the graph and the pool together. The graph calculates the lifetimes while it compiles and passes them
    // to the resource type. The pool can then use one image for two textures with the same descriptor, if their
    // lifetimes don't overlap.
    //
    // That needs three stages. Each stage reads the texture of the previous one, so the textures of neighboring stages
    // always overlap. Only the textures of Stage0 and Stage2 don't.
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    TargetHandle first, second;

    struct SeedData {
        TargetHandle Output;
        PassProbe Probe;
    };

    struct StageData {
        TargetHandle Input;
        TargetHandle Output;
        PassProbe Probe;
    };

    graph.AddPass<SeedData>(
        "Stage0",
        [&first, &fixture](FrameGraph<Backend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<Texture>("Stage0", fixture.Target);
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second, &fixture](FrameGraph<Backend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first);
            data.Output = builder.Create<Texture>("Stage1", fixture.Target);
            second = data.Output;
        },
        [](const StageData &, FrameGraphPassContext<Backend> &) {});

    // The texture of Stage0 isn't needed after Stage1, so this stage can use its image.
    graph.AddPass<StageData>(
        "Stage2",
        [&second, &fixture](FrameGraph<Backend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(second);
            data.Output = builder.Create<Texture>("Stage2", fixture.Target);
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // There are two images for three textures. The pool can only do that because the graph has passed the lifetimes.
    // Without them, every texture would need its own image.
    REQUIRE(fixture.Dev.Transients().GetStatistics().ImagesCreatedThisFrame == 2);
    REQUIRE(fixture.Dev.Context().ImagesCreated() == 2);
}

TEST_CASE("FrameGraphTexture - Disjoint lifetimes share bytes in the memory plan", "[framegraph][aliasing][resources]") {
    // The same three stages with a backend that shares memory. The plan must let the same two textures share memory for
    // which the pool used one image.
    AliasingResourceFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;

    AliasedTargetHandle previous;

    struct PassData {
        AliasedTargetHandle Output;
    };

    for (const StaticString name : { StaticString{ "Stage0" }, StaticString{ "Stage1" }, StaticString{ "Stage2" } }) {
        graph.AddPass<PassData>(
            name,
            [&](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
                if (previous.IsValid()) {
                    (void)builder.Read(previous);
                }

                data.Output = builder.Create<AliasedTexture>(name, fixture.Target);
                previous = data.Output;
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});
    }

    graph.Compile();

    const u64 textureBytes = fixture.Dev.GetTransientRegistry().Requirements(fixture.Target).Size;

    REQUIRE(textureBytes > 0);
    REQUIRE(graph.GetAliasingReport().ResourceCount == 3);
    REQUIRE(graph.GetAliasingReport().SavedBytes() == textureBytes);
}

TEST_CASE("FrameGraphTexture - An import needs no registered descriptor and stays out of the memory plan", "[framegraph][aliasing][resources]") {
    AliasingResourceFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;

    struct PassData {
        AliasedTargetHandle Imported;
        AliasedTargetHandle Created;
    };

    const AliasedTargetHandle imported = graph.Import("Imported", AliasedTexture{}, {});

    graph.AddPass<PassData>(
        "Draw",
        [&fixture, imported](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Imported = builder.Write(imported);
            data.Created = builder.Create<AliasedTexture>("Created", fixture.Target);
        },
        [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    const u64 createdBytes = fixture.Dev.GetTransientRegistry().Requirements(fixture.Target).Size;

    REQUIRE(createdBytes > 0);
    REQUIRE(graph.GetExecutionOrder().size() == 1);
    REQUIRE(graph.GetAliasingReport().ResourceCount == 1);
    REQUIRE(graph.GetAliasingReport().UnaliasedBytes == createdBytes);
}

TEST_CASE("FrameGraphTexture - Overlapping lifetimes get separate pooled images", "[framegraph][transientpool][resources]") {
    // The opposite of the test above: the descriptors are the same, but both textures are needed at the same time, so
    // they must not get the same image.
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    TargetHandle first, second;

    struct ProduceData {
        TargetHandle Output;
        PassProbe Probe;
    };

    struct ConsumeData {
        TargetHandle First;
        TargetHandle Second;
        PassProbe Probe;
    };

    graph.AddPass<ProduceData>(
        "ProduceA",
        [&first, &fixture](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<Texture>("A", fixture.Target);
            first = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<ProduceData>(
        "ProduceB",
        [&second, &fixture](FrameGraph<Backend>::Builder &builder, ProduceData &data) {
            data.Output = builder.Create<Texture>("B", fixture.Target);
            second = data.Output;
        },
        [](const ProduceData &, FrameGraphPassContext<Backend> &) {});

    // This pass reads both textures, so their lifetimes overlap.
    graph.AddPass<ConsumeData>(
        "Combine",
        [&first, &second](FrameGraph<Backend>::Builder &builder, ConsumeData &data) {
            data.First = builder.Read(first);
            data.Second = builder.Read(second);
            builder.MarkSideEffect();
        },
        [](const ConsumeData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(fixture.Dev.Transients().GetStatistics().ImagesCreatedThisFrame == 2);
}

TEST_CASE("FrameGraphTexture - A pass binds the image the pool handed over", "[framegraph][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    u32 boundImageId = 0;

    struct PassData {
        TargetHandle Target;
        u32 *BoundImageId = nullptr;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "Bind",
        [&boundImageId, &fixture](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Target = builder.Create<Texture>("Target", fixture.Target);
            data.BoundImageId = &boundImageId;
            builder.MarkSideEffect();
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &ctx) { *data.BoundImageId = ctx.Resources.Get(data.Target).Image().Id; });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // The ids of the mock context start at 1. This id therefore proves that the pass received an acquired image, and
    // not a handle that was never set.
    REQUIRE(boundImageId == 1);
}

TEST_CASE("FrameGraphTexture - A barrier names the pooled image", "[framegraph][barriers][resources]") {
    // The entries of the graph count from 0, and the images of the pool count from 1. The last texture also gets the
    // image of the first one again. If a barrier used the id of the entry and not that of the image, every number below
    // would be different.
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    TargetHandle first, second;

    struct SeedData {
        TargetHandle Output;
    };

    struct StageData {
        TargetHandle Input;
        TargetHandle Output;
    };

    graph.AddPass<SeedData>(
        "Stage0",
        [&first, &fixture](FrameGraph<Backend>::Builder &builder, SeedData &data) {
            data.Output = builder.Create<Texture>("Stage0", fixture.Target, ATTACHMENT);
            first = data.Output;
        },
        [](const SeedData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<StageData>(
        "Stage1",
        [&first, &second, &fixture](FrameGraph<Backend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(first, SAMPLED);
            data.Output = builder.Create<Texture>("Stage1", fixture.Target, ATTACHMENT);
            second = data.Output;
        },
        [](const StageData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<StageData>(
        "Stage2",
        [&second, &fixture](FrameGraph<Backend>::Builder &builder, StageData &data) {
            data.Input = builder.Read(second, SAMPLED);
            data.Output = builder.Create<Texture>("Stage2", fixture.Target, ATTACHMENT);
            builder.MarkSideEffect();
        },
        [](const StageData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(fixture.BarrierBatches().size() == 3);
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(1):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment));
    REQUIRE(fixture.BarrierBatches()[1] == "Batch(2):" + Transition(1, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                                               Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment));

    // This is image 1 again. Its old contents are discarded after Stage1 has finished sampling them.
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(2):" + Transition(2, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                                               Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED.Stages));
}

TEST_CASE("FrameGraphBuffer - A barrier names the pooled buffer", "[framegraph][barriers][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    ScratchHandle scratch;

    struct PassData {
        ScratchHandle Scratch;
    };

    graph.AddPass<PassData>(
        "Fill",
        [&scratch, &fixture](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Scratch = builder.Create<Buffer>(
                "Scratch", fixture.Scratch, ResourceUsage{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite });
            scratch = data.Scratch;
        },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    graph.AddPass<PassData>(
        "Draw",
        [&scratch](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data.Scratch = builder.Read(scratch, ResourceUsage{ .Stages = PipelineStage::DrawIndirect, .Access = AccessFlags::IndirectCommandRead });
            builder.MarkSideEffect();
        },
        [](const PassData &, FrameGraphPassContext<Backend> &) {});

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    // The only entry of the graph has id 0, and the first buffer of the pool has id 1.
    REQUIRE(fixture.BarrierBatches().size() == 2);
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(1):" + BufferTransition(1, PipelineStage::None, PipelineStage::ComputeShader));
    REQUIRE(fixture.BarrierBatches()[1] == "Batch(1):" + BufferTransition(1, PipelineStage::ComputeShader, PipelineStage::DrawIndirect));
}

TEST_CASE("FrameGraph - A reused texture and buffer wait for the frame before", "[framegraph][barriers][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    struct PassData {
        TargetHandle Target;
        ScratchHandle Scratch;
    };

    for (u32 frame = 0; frame < 2; ++frame) {
        TargetHandle target;
        ScratchHandle scratch;

        fixture.Dev.Transients().ResetFrame();

        graph.AddPass<PassData>(
            "Write",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Target = builder.Create<Texture>("Target", fixture.Target, ATTACHMENT);
                data.Scratch = builder.Create<Buffer>("Scratch", fixture.Scratch, FILLED);
                target = data.Target;
                scratch = data.Scratch;
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.AddPass<PassData>(
            "Read",
            [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Target = builder.Read(target, SAMPLED);
                data.Scratch = builder.Read(scratch, DRAWN_FROM);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));
        graph.Reset();
    }

    REQUIRE(fixture.Dev.Context().ImagesCreated() == 1);
    REQUIRE(fixture.Dev.Context().BuffersCreated() == 1);

    const std::string writeToRead = "Batch(2):" + Transition(1, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                                    BufferTransition(1, PipelineStage::ComputeShader, PipelineStage::DrawIndirect);

    REQUIRE(fixture.BarrierBatches().size() == 4);

    // In the first frame, both resources are new, so there is nothing to wait for.
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(2):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                                               BufferTransition(1, PipelineStage::None, PipelineStage::ComputeShader));
    REQUIRE(fixture.BarrierBatches()[1] == writeToRead);

    // The second frame gets the same two resources. It must wait for the last pass of the first frame that used them.
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(2):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED.Stages) +
                                               BufferTransition(1, PipelineStage::DrawIndirect, PipelineStage::ComputeShader));
    REQUIRE(fixture.BarrierBatches()[3] == writeToRead);
}

TEST_CASE("FrameGraphTexture - A reused image waits for its real last user, not for a texture that died earlier in the frame",
          "[framegraph][barriers][resources]") {
    // The second texture starts after the last use of the first one, so they could share memory. This backend can't do
    // that, so the second texture gets the image that it had in the previous frame, which was last sampled by a compute
    // pass.
    constexpr ResourceUsage SAMPLED_BY_COMPUTE{ .Stages = PipelineStage::ComputeShader,
                                                .Access = AccessFlags::ShaderSampledRead,
                                                .Layout = ImageLayout::ShaderReadOnly };

    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    const TransientTextureID smaller =
        fixture.Dev.GetTransientRegistry().Register(TextureDescriptor{ .Extents = Extent3D{ 960, 540, 1 }, .Format = Format::RGBA8Unorm });

    struct PassData {
        TargetHandle Texture;
    };

    const auto body = [](const PassData &, FrameGraphPassContext<Backend> &) {};

    for (u32 frame = 0; frame < 2; ++frame) {
        TargetHandle first, second;

        fixture.Dev.Transients().ResetFrame();

        const auto addWrite = [&](StaticString name, TransientTextureID descriptor, TargetHandle &handle) {
            graph.AddPass<PassData>(
                name,
                [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                    data.Texture = builder.Create<Texture>(name, descriptor, ATTACHMENT);
                    handle = data.Texture;
                },
                body);
        };

        const auto addRead = [&](StaticString name, const TargetHandle &handle, const ResourceUsage &usage) {
            graph.AddPass<PassData>(
                name,
                [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
                    data.Texture = builder.Read(handle, usage);
                    builder.MarkSideEffect();
                },
                body);
        };

        addWrite("Draw first", fixture.Target, first);
        addRead("Sample first", first, SAMPLED);
        addWrite("Draw second", smaller, second);
        addRead("Sample second", second, SAMPLED_BY_COMPUTE);

        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));
        graph.Reset();
    }

    REQUIRE(fixture.Dev.Context().ImagesCreated() == 2);
    REQUIRE(fixture.BarrierBatches().size() == 8);

    // In the first frame, the image is new, so there is nothing to wait for.
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(1):" + Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment));

    REQUIRE(fixture.BarrierBatches()[6] ==
            "Batch(1):" + Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED_BY_COMPUTE.Stages));
}

TEST_CASE("FrameGraphTexture - Only the first barrier waits for the image's last user", "[framegraph][barriers][resources]") {
    ResourceFixture fixture;
    BarrierBatch<Backend> batch;

    const ResourceBarrier firstUse{ .Before = {}, .After = ATTACHMENT };
    const ResourceBarrier laterUse{ .Before = ATTACHMENT, .After = SAMPLED };

    // This image is new, so there is nothing to wait for. Later barriers stay as the graph planned them.
    Texture texture;
    texture.Acquire(fixture.Target, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED }, {}, fixture.Context);
    texture.AppendBarrier(firstUse, batch);
    texture.AppendBarrier(laterUse, batch);

    // A second texture uses the same image later in the frame.
    Texture reused;
    reused.Acquire(fixture.Target, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = SAMPLED }, {}, fixture.Context);
    reused.AppendBarrier(firstUse, batch);
    reused.AppendBarrier(laterUse, batch);

    REQUIRE(fixture.Dev.Context().ImagesCreated() == 1);
    REQUIRE(batch.BufferBarriers.empty());
    REQUIRE(batch.ImageBarriers.size() == 4);

    REQUIRE(batch.ImageBarriers[0].Before == ResourceUsage{});
    REQUIRE(batch.ImageBarriers[1].Before == ATTACHMENT);

    // The barrier must wait for the stages and the access of the previous user. Its old layout is Undefined, which
    // discards the old contents.
    REQUIRE(batch.ImageBarriers[2].Before == ResourceUsage{ .Stages = SAMPLED.Stages, .Access = SAMPLED.Access, .Layout = ImageLayout::Undefined });
    REQUIRE(batch.ImageBarriers[3].Before == ATTACHMENT);

    for (usize i = 0; i < batch.ImageBarriers.size(); ++i) {
        REQUIRE(batch.ImageBarriers[i].Image.Id == reused.Image().Id);
        REQUIRE(batch.ImageBarriers[i].After == (0 == i % 2 ? ATTACHMENT : SAMPLED));
    }
}

TEST_CASE("FrameGraphBuffer - Only the first barrier waits for the buffer's last user", "[framegraph][barriers][resources]") {
    ResourceFixture fixture;
    BarrierBatch<Backend> batch;

    const ResourceBarrier firstUse{ .Before = {}, .After = FILLED };
    const ResourceBarrier laterUse{ .Before = FILLED, .After = DRAWN_FROM };

    // This buffer is new, so there is nothing to wait for. Later barriers stay as the graph planned them.
    Buffer buffer;
    buffer.Acquire(fixture.Scratch, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = DRAWN_FROM }, {}, fixture.Context);
    buffer.AppendBarrier(firstUse, batch);
    buffer.AppendBarrier(laterUse, batch);

    // Another buffer of the graph uses the same one later in the frame.
    Buffer reused;
    reused.Acquire(fixture.Scratch, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_FROM }, {}, fixture.Context);
    reused.AppendBarrier(firstUse, batch);
    reused.AppendBarrier(laterUse, batch);

    REQUIRE(fixture.Dev.Context().BuffersCreated() == 1);
    REQUIRE(batch.ImageBarriers.empty());
    REQUIRE(batch.BufferBarriers.size() == 4);

    REQUIRE(batch.BufferBarriers[0].Before == ResourceUsage{});
    REQUIRE(batch.BufferBarriers[1].Before == FILLED);
    REQUIRE(batch.BufferBarriers[2].Before == DRAWN_FROM);
    REQUIRE(batch.BufferBarriers[3].Before == FILLED);

    for (usize i = 0; i < batch.BufferBarriers.size(); ++i) {
        REQUIRE(batch.BufferBarriers[i].Buffer.Id == reused.Buffer().Id);
        REQUIRE(batch.BufferBarriers[i].After == (0 == i % 2 ? FILLED : DRAWN_FROM));
    }
}

TEST_CASE("FrameGraph - Wrapped images and buffers are used as they are, and cost the graph nothing", "[framegraph][barriers][resources][import]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    const TargetHandle target =
        graph.Import("Window", Texture::Wrap({ .Id = 7 }), { .Initial = { .Stages = PipelineStage::ColorAttachmentOutput }, .Final = SAMPLED });
    const ScratchHandle scratch = graph.Import("Objects", Buffer::Wrap({ .Id = 9 }), { .Initial = DRAWN_FROM, .Final = DRAWN_FROM });

    struct PassData {
        TargetHandle Target;
        ScratchHandle Scratch;
        std::pair<u32, u32> *Bound = nullptr;
    };

    std::pair<u32, u32> bound{};

    graph.AddPass<PassData>(
        "Draw",
        [&](FrameGraph<Backend>::Builder &builder, PassData &data) {
            data = { .Target = builder.Write(target, ATTACHMENT), .Scratch = builder.Write(scratch, FILLED), .Bound = &bound };
        },
        [](const PassData &data, FrameGraphPassContext<Backend> &context) {
            *data.Bound = { context.Resources.Get(data.Target).Image().Id, context.Resources.Get(data.Scratch).Buffer().Id };
        });

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    REQUIRE(bound == std::pair{ 7U, 9U });
    REQUIRE(fixture.BarrierBatches() ==
            std::vector{ "Batch(2):" + Transition(7, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(PipelineStage::ColorAttachmentOutput) +
                             BufferTransition(9, PipelineStage::DrawIndirect, PipelineStage::ComputeShader),
                         "Batch(2):" + Transition(7, ImageLayout::ColorAttachment, ImageLayout::ShaderReadOnly) +
                             BufferTransition(9, PipelineStage::ComputeShader, PipelineStage::DrawIndirect) });

    REQUIRE(graph.GetAliasingReport().ResourceCount == 0);
    REQUIRE(fixture.Dev.Context().ImagesCreated() == 0);
    REQUIRE(fixture.Dev.Context().BuffersCreated() == 0);

    // The caller can get both imported resources back from the graph, because they still exist after the frame.
    REQUIRE(graph.GetResource(target).Image().Id == 7);
    REQUIRE(graph.GetResource(scratch).Buffer().Id == 9);
    REQUIRE(graph.GetResource(target).RequiresDiscard());
    REQUIRE(graph.GetResource(scratch).RequiresDiscard());
}

TEST_CASE("FrameGraph - Without memory for a texture, no pass runs and only the imports are finished", "[framegraph][resources][import]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;
    const TransientTextureID other =
        fixture.Dev.GetTransientRegistry().Register(TextureDescriptor{ .Extents = Extent3D{ 1920, 1080, 1 }, .Format = Format::R8Unorm });

    const auto record = [&](bool parallel) {
        graph.Reset();
        fixture.Dev.Transients().ResetFrame();
        fixture.Frame.BeginFrame(0);

        const TargetHandle window = graph.Import(
            "Window",
            Texture::Wrap({ .Id = 7 }),
            { .Initial = { .Stages = PipelineStage::ColorAttachmentOutput }, .Final = { .Stages = PipelineStage::None, .Layout = ImageLayout::Present } });
        const TargetHandle history = graph.Import("History", Texture::Wrap({ .Id = 8 }), { .Initial = SAMPLED, .Final = SAMPLED });

        struct PassData {};

        graph.AddPass<PassData>(
            "Draw",
            [&](FrameGraph<Backend>::Builder &builder, PassData &) {
                (void)builder.Read(history, SAMPLED);
                (void)builder.Create<Texture>("First", fixture.Target, ATTACHMENT);
                (void)builder.Create<Texture>("Second", other, ATTACHMENT);
                (void)builder.Write(window, ATTACHMENT);
            },
            [](const PassData &, FrameGraphPassContext<Backend> &context) { context.Commands.Commands.emplace_back("Body"); });

        graph.Compile();

        // The commands that the caller recorded itself must come first. They must also stay if only the memory for the
        // graph is missing.
        fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Commands.emplace_back("Upload");

        const bool drawn = parallel ? graph.RecordParallel(fixture.Frame) : graph.Execute(fixture.Frame);
        fixture.Frame.EndFrame();

        std::vector<std::string> commands;
        for (const auto *list : fixture.Frame.Lists(QueueType::Graphics)) {
            commands.append_range(list->Commands);
        }

        return std::pair{ drawn, commands };
    };

    const auto [firstDrawn, firstCommands] = record(false);
    REQUIRE(firstDrawn);
    REQUIRE(std::ranges::contains(firstCommands, std::string("Body")));

    // Wait until the pool only contains the first of the two textures.
    for (u32 frame = 0; frame < 10; ++frame) {
        fixture.Dev.Transients().ResetFrame();
        REQUIRE(fixture.Dev.Transients().Acquire(fixture.Target).Image.Valid());
    }

    REQUIRE(fixture.Dev.Transients().GetStatistics().ImageCount == 1);
    fixture.Dev.Context().FailResourceCreates = true;

    for (const bool parallel : { false, true }) {
        CAPTURE(parallel);
        const auto [drawn, commands] = record(parallel);
        REQUIRE_FALSE(drawn);
        REQUIRE(graph.GetExecutionOrder().empty());

        // The pass didn't run, but it wasn't culled either.
        REQUIRE(graph.GetStatistics().PassesDeclared == 1);
        REQUIRE(graph.GetStatistics().PassesCulled == 0);

        // The imported history texture is already in its final state, so it needs no barrier.
        REQUIRE(commands == std::vector<std::string>{ "Begin",
                                                      "Upload",
                                                      "Batch(1):" + Transition(7, ImageLayout::Undefined, ImageLayout::Present) +
                                                          Discard(PipelineStage::ColorAttachmentOutput),
                                                      "End" });
    }

    fixture.Dev.Context().FailResourceCreates = false;

    // The first texture was acquired in the failed frames, so nobody knows its real last usage. The second one is new.
    const auto [drawn, commands] = record(false);
    REQUIRE(drawn);
    REQUIRE(commands.at(3) == "Batch(3):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(PipelineStage::AllCommands) +
                                  Transition(3, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                                  Transition(7, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(PipelineStage::ColorAttachmentOutput));
    REQUIRE(commands.at(4) == "Body");
}

TEST_CASE("FrameGraphBuffer - Sizing is exact and reaches the aliasing report", "[framegraph][resources]") {
    AliasingResourceFixture fixture;
    FrameGraph<AliasingBackend> &graph = fixture.Graph;

    struct PassData {
        AliasedScratchHandle Scratch;
        PassProbe Probe;
    };

    graph.AddPass<PassData>(
        "Compute",
        [&fixture](FrameGraph<AliasingBackend>::Builder &builder, PassData &data) {
            data.Scratch = builder.Create<AliasedBuffer>("Scratch", fixture.Scratch);
            builder.MarkSideEffect();
        },
        [](const PassData &, FrameGraphPassContext<AliasingBackend> &) {});

    graph.Compile();

    REQUIRE(graph.GetAliasingReport().ResourceCount == 1);
    REQUIRE(graph.GetAliasingReport().UnaliasedBytes == SCRATCH_DESCRIPTOR.Size);
}

// ===========================================================================================
// Attachments
// ===========================================================================================

namespace {

    using Commands = std::vector<std::string>;

    struct DrawData {
        TargetHandle Color;
        TargetHandle Depth;
    };

    /** @brief The body of a pass. It only shows at which point it ran. */
    template <typename TPassData> void WriteBody(const TPassData &, FrameGraphPassContext<Backend> &context) {
        context.Commands.Commands.emplace_back("Body");
    }

    /** @brief A window image, as the swapchain hands it out. */
    constexpr RendererTests::MockImage WINDOW_IMAGE{ .Id = 7, .Extents = Extent3D{ 1920, 1080, 1 } };

    constexpr ImportState WINDOW_STATE{ .Initial = { .Stages = PipelineStage::ColorAttachmentOutput }, .Final = { .Layout = ImageLayout::Present } };

} // namespace

TEST_CASE("FrameGraph - Attachments are drawn into between their barriers and the next pass", "[framegraph][attachments][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    const TargetHandle window = graph.Import("Window", Texture::Wrap(WINDOW_IMAGE), WINDOW_STATE);
    TargetHandle drawn;

    graph.AddPass<DrawData>(
        "Draw",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            data.Color = builder.AddColorAttachment(window, { .ClearColor = glm::vec4(0.1F, 0.2F, 0.3F, 0.4F) });
            data.Depth = builder.SetDepthAttachment(builder.Create<Texture>("Depth", fixture.Target), { .Load = LoadOp::DontCare, .ClearDepth = 0.5F });
            drawn = data.Color;
        },
        &WriteBody<DrawData>);

    // Drawing into an image creates a new version of it, as `Write` does.
    REQUIRE(drawn.IsValid());
    REQUIRE(drawn != window);

    graph.AddPass<DrawData>(
        "Blend",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) { data.Color = builder.AddColorAttachment(drawn, { .Load = LoadOp::Load }); },
        &WriteBody<DrawData>);

    graph.Compile();
    REQUIRE(graph.Execute(fixture.Frame));

    const RendererTests::MockCommandList &list = fixture.Frame.AcquireCommandList(0, QueueType::Graphics);

    REQUIRE(list.Commands == Commands{
                                 "Begin",
                                 "BeginLabel(Draw)",
                                 "Batch(2):" + Transition(7, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                                     Discard(PipelineStage::ColorAttachmentOutput) + Transition(1, ImageLayout::Undefined, ImageLayout::DepthStencilAttachment),
                                 "BeginRendering(1920x1080): color 7 depth 1",
                                 "SetViewport(0, 0, 1920, 1080)",
                                 "SetScissor(0, 0, 1920, 1080)",
                                 "Body",
                                 "EndRendering",
                                 "EndLabel",
                                 "BeginLabel(Blend)",
                                 "Batch(1):" + Transition(7, ImageLayout::ColorAttachment, ImageLayout::ColorAttachment),
                                 "BeginRendering(1920x1080): color 7",
                                 "SetViewport(0, 0, 1920, 1080)",
                                 "SetScissor(0, 0, 1920, 1080)",
                                 "Body",
                                 "EndRendering",
                                 "EndLabel",
                                 "Batch(1):" + Transition(7, ImageLayout::ColorAttachment, ImageLayout::Present),
                             });

    REQUIRE(list.Renderings.size() == 2);
    REQUIRE(list.Renderings[0].Colors.at(0).Options.Load == LoadOp::Clear);
    REQUIRE(list.Renderings[0].Colors.at(0).Options.ClearColor == glm::vec4(0.1F, 0.2F, 0.3F, 0.4F));
    REQUIRE(list.Renderings[0].Depth.Options.Load == LoadOp::DontCare);
    REQUIRE(list.Renderings[0].Depth.Options.ClearDepth == 0.5F);
    REQUIRE(list.Renderings[1].Colors.at(0).Options.Load == LoadOp::Load);
}

TEST_CASE("FrameGraph - An attachment is kept only if something needs it later", "[framegraph][attachments][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    const TargetHandle window = graph.Import("Window", Texture::Wrap(WINDOW_IMAGE), WINDOW_STATE);
    TargetHandle sampled, ordering, drawnAgain, readByCulledPass, depth;

    graph.AddPass<DrawData>(
        "Draw",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &) {
            sampled = builder.AddColorAttachment(builder.Create<Texture>("Sampled", fixture.Target));
            ordering = builder.AddColorAttachment(builder.Create<Texture>("Ordering", fixture.Target));
            drawnAgain = builder.AddColorAttachment(builder.Create<Texture>("DrawnAgain", fixture.Target));
            readByCulledPass = builder.AddColorAttachment(builder.Create<Texture>("ReadByCulledPass", fixture.Target));
            (void)builder.AddColorAttachment(builder.Create<Texture>("Unused", fixture.Target));
            (void)builder.AddColorAttachment(window);
            depth = builder.SetDepthAttachment(builder.Create<Texture>("Depth", fixture.Target));
        },
        &WriteBody<DrawData>);

    graph.AddPass<DrawData>(
        "Culled",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            (void)builder.Read(readByCulledPass, SAMPLED);
            data.Color = builder.Create<Texture>("Ignored", fixture.Target, ATTACHMENT);
        },
        &WriteBody<DrawData>);

    graph.AddPass<DrawData>(
        "Read",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &) {
            (void)builder.Read(sampled, SAMPLED);
            (void)builder.Read(ordering);
            builder.MarkSideEffect();
        },
        &WriteBody<DrawData>);

    graph.AddPass<DrawData>(
        "Blend",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            data.Color = builder.AddColorAttachment(drawnAgain, { .Load = LoadOp::Load });
            data.Depth = builder.SetDepthAttachment(depth, { .Load = LoadOp::Load });
            builder.MarkSideEffect();
        },
        &WriteBody<DrawData>);

    graph.Compile();
    REQUIRE(graph.GetExecutionOrder().size() == 3);
    REQUIRE(graph.Execute(fixture.Frame));

    const std::vector<RendererTests::MockRendering> &renderings = fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Renderings;
    REQUIRE(renderings.size() == 2);

    const auto stores = [](const RendererTests::MockRendering &rendering) {
        return rendering.Colors | std::views::transform(&ColorAttachment<RendererTests::MockImage>::Store) | std::ranges::to<std::vector>();
    };

    REQUIRE(stores(renderings[0]) == std::vector{ StoreOp::Store, StoreOp::Store, StoreOp::Store, StoreOp::DontCare, StoreOp::DontCare, StoreOp::Store });
    REQUIRE(renderings[0].Depth.Store == StoreOp::Store);

    // Nothing uses the attachments after this last pass, so their contents don't have to be stored.
    REQUIRE(stores(renderings[1]) == std::vector{ StoreOp::DontCare });
    REQUIRE(renderings[1].Depth.Store == StoreOp::DontCare);
}

TEST_CASE("FrameGraph - An attachment is declared with every access that drawing makes", "[framegraph][attachments][barriers]") {
    ResourceFixture fixture;

    fixture.Graph.AddPass<DrawData>(
        "Draw",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            data.Color = builder.AddColorAttachment(builder.Create<Texture>("Color", fixture.Target));
            data.Depth = builder.SetDepthAttachment(builder.Create<Texture>("Depth", fixture.Target));
            builder.MarkSideEffect();
        },
        &WriteBody<DrawData>);

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));

    const auto &barriers = fixture.Frame.AcquireCommandList(0, QueueType::Graphics).ImageBarriers;

    REQUIRE(barriers.size() == 2);
    REQUIRE(barriers[0].After == ResourceUsage{ .Stages = PipelineStage::ColorAttachmentOutput,
                                                .Access = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite,
                                                .Layout = ImageLayout::ColorAttachment });
    REQUIRE(barriers[1].After == ResourceUsage{ .Stages = PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
                                                .Access = AccessFlags::DepthStencilAttachmentRead | AccessFlags::DepthStencilAttachmentWrite,
                                                .Layout = ImageLayout::DepthStencilAttachment });
}

TEST_CASE("FrameGraph - Color attachments are in the order they were added, not created", "[framegraph][attachments][resources]") {
    ResourceFixture fixture;

    struct GBufferData {
        std::array<TargetHandle, kMaxColorAttachments> Targets;
    };

    fixture.Graph.AddPass<GBufferData>(
        "GBuffer",
        [&](FrameGraph<Backend>::Builder &builder, GBufferData &data) {
            for (TargetHandle &target : data.Targets) {
                target = builder.Create<Texture>("Target", fixture.Target);
            }

            for (TargetHandle &target : data.Targets | std::views::reverse) {
                target = builder.AddColorAttachment(target);
                REQUIRE(target.IsValid());
            }

            builder.MarkSideEffect();
        },
        &WriteBody<GBufferData>);

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));

    REQUIRE(std::ranges::contains(fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Commands,
                                  std::string("BeginRendering(1920x1080): color 8 color 7 color 6 color 5 color 4 color 3 color 2 color 1")));
}

TEST_CASE("FrameGraph - Every pass draws into its own attachments, however they are recorded", "[framegraph][attachments][record]") {
    using ParallelTexture = FrameGraphTexture<RecordingBackend>;

    struct PassData {
        u32 Pass = 0;
    };

    constexpr u32 PASS_COUNT = 24;
    const u32 groupCount = GENERATE(1U, 2U, 7U);
    CAPTURE(groupCount);

    Device<RecordingBackend> device{ DeviceCreationInfo{} };
    FrameContext<RecordingBackend> frame{ device.Context(), 0, groupCount, 0 };
    REQUIRE(frame.Initialize() == StatusCode::Successful);

    FrameGraph<RecordingBackend> graph{ device };
    const TransientTextureID target = device.GetTransientRegistry().Register(TARGET_DESCRIPTOR);

    // Run two frames. The second one shows that the attachments of the first one are gone.
    for (u32 frameIndex = 0; frameIndex < 2; ++frameIndex) {
        graph.Reset();
        device.Transients().ResetFrame();
        frame.BeginFrame(frameIndex);

        Commands expected;

        for (u32 pass = 0; pass < PASS_COUNT; ++pass) {
            // The passes have 0 to 3 color attachments. Every second group of four passes also has a depth attachment.
            // The ids and the sizes of the images show which pass they belong to.
            const u32 colorCount = pass % 4;
            const bool hasDepth = 0 != pass / 4 % 2;
            const Extent3D size{ pass + 1, pass + 2, 1 };
            std::string line = std::format("BeginRendering({}x{}):", size.Width, size.Height);

            const auto import = [&](u32 id) { return graph.Import("Image", ParallelTexture::Wrap({ .Id = id, .Extents = size }), {}); };

            graph.AddPass<PassData>(
                "Pass",
                [&](FrameGraph<RecordingBackend>::Builder &builder, PassData &data) {
                    data.Pass = pass;
                    builder.MarkSideEffect();

                    for (u32 color = 0; color < colorCount; ++color) {
                        const u32 id = (100 * (pass + 1)) + color;
                        REQUIRE(builder.AddColorAttachment(import(id)).IsValid());
                        line += std::format(" color {}", id);
                    }

                    if (hasDepth) {
                        const u32 id = (100 * (pass + 1)) + 99;
                        REQUIRE(builder.SetDepthAttachment(import(id)).IsValid());
                        line += std::format(" depth {}", id);
                    }
                },
                [](const PassData &data, FrameGraphPassContext<RecordingBackend> &context) {
                    context.Commands.Commands.push_back(std::format("Pass {}", data.Pass));
                });

            if (colorCount > 0 || hasDepth) {
                expected.push_back(line);
                expected.push_back(std::format("SetViewport(0, 0, {}, {})", size.Width, size.Height));
                expected.push_back(std::format("SetScissor(0, 0, {}, {})", size.Width, size.Height));
                expected.push_back(std::format("Pass {}", pass));
                expected.emplace_back("EndRendering");
            } else {
                expected.push_back(std::format("Pass {}", pass));
            }

            // The attachments of a culled pass are stored between those of its neighbors.
            graph.AddPass<PassData>(
                "Culled",
                [&](FrameGraph<RecordingBackend>::Builder &builder, PassData &) {
                    (void)builder.AddColorAttachment(builder.Create<ParallelTexture>("Unused", target));
                },
                [](const PassData &, FrameGraphPassContext<RecordingBackend> &) { FAIL("A culled pass must not run."); });
        }

        graph.Compile();
        REQUIRE(graph.RecordParallel(frame));
        frame.EndFrame();

        Commands recorded;

        for (const auto *list : frame.Lists(QueueType::Graphics)) {
            std::ranges::copy_if(list->Commands, std::back_inserter(recorded), [](const std::string &command) {
                return "Begin" != command && "End" != command && !command.starts_with("Batch") && !command.contains("Label");
            });
        }

        REQUIRE(recorded == expected);
    }
}

TEST_CASE("FrameGraph - A pass can draw only depth", "[framegraph][attachments][resources]") {
    ResourceFixture fixture;

    fixture.Graph.AddPass<DrawData>(
        "Shadow",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            data.Depth = builder.SetDepthAttachment(builder.Create<Texture>("Shadow", fixture.Target));
            builder.MarkSideEffect();
        },
        &WriteBody<DrawData>);

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));

    REQUIRE(fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Commands ==
            Commands{ "Begin",
                      "BeginLabel(Shadow)",
                      "Batch(1):" + Transition(1, ImageLayout::Undefined, ImageLayout::DepthStencilAttachment),
                      "BeginRendering(1920x1080): depth 1",
                      "SetViewport(0, 0, 1920, 1080)",
                      "SetScissor(0, 0, 1920, 1080)",
                      "Body",
                      "EndRendering",
                      "EndLabel" });
}

TEST_CASE("FrameGraph - A pass without attachments draws into nothing", "[framegraph][attachments][resources]") {
    ResourceFixture fixture;

    fixture.Graph.AddPass<DrawData>(
        "Compute",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) {
            data.Color = builder.Create<Texture>(
                "Output",
                fixture.Target,
                ResourceUsage{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite, .Layout = ImageLayout::General });
            builder.MarkSideEffect();
        },
        &WriteBody<DrawData>);

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));

    REQUIRE(fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Commands ==
            Commands{ "Begin", "BeginLabel(Compute)", "Batch(1):" + Transition(1, ImageLayout::Undefined, ImageLayout::General), "Body", "EndLabel" });
}

TEST_CASE("FrameGraph - An import that arrives with contents can keep them", "[framegraph][attachments][resources][import]") {
    ResourceFixture fixture;
    const TargetHandle history = fixture.Graph.Import("History", Texture::Wrap(WINDOW_IMAGE), { .Initial = SAMPLED, .Final = SAMPLED });

    fixture.Graph.AddPass<DrawData>(
        "Accumulate",
        [&](FrameGraph<Backend>::Builder &builder, DrawData &data) { data.Color = builder.AddColorAttachment(history, { .Load = LoadOp::Load }); },
        &WriteBody<DrawData>);

    fixture.Graph.Compile();
    REQUIRE(fixture.Graph.Execute(fixture.Frame));

    REQUIRE(fixture.BarrierBatches().front() == "Batch(1):" + Transition(7, ImageLayout::ShaderReadOnly, ImageLayout::ColorAttachment));
    REQUIRE(fixture.Frame.AcquireCommandList(0, QueueType::Graphics).Renderings.at(0).Colors.at(0).Options.Load == LoadOp::Load);
}

TEST_CASE("FrameGraph - Attachments allocate nothing once warmed up", "[framegraph][attachments][alloc]") {
    // The command list of this backend does nothing. The one of `MockBackend` allocates text for every command.
    using SilentBackend = RendererTests::MockParallelBackend;
    using SilentTexture = FrameGraphTexture<SilentBackend>;

    struct PassData {};

    Device<SilentBackend> device{ DeviceCreationInfo{} };
    FrameContext<SilentBackend> frame{ device.Context(), 0, 8, 0 };
    REQUIRE(StatusCode::Successful == frame.Initialize());

    // This is fewer than the number of passes below, so the arrays must grow in the first frame.
    FrameGraph<SilentBackend> graph{ device, FrameGraphConfig{ .ExpectedPasses = 4, .ExpectedResources = 4 } };
    const TransientTextureID target = device.GetTransientRegistry().Register(TARGET_DESCRIPTOR);

    const auto runFrame = [&](u64 frameIndex) {
        graph.Reset();
        device.Transients().ResetFrame();
        frame.BeginFrame(frameIndex);

        for (u32 pass = 0; pass < 32; ++pass) {
            graph.AddPass<PassData>(
                "Pass",
                [&](FrameGraph<SilentBackend>::Builder &builder, PassData &) {
                    (void)builder.AddColorAttachment(builder.Create<SilentTexture>("First", target));
                    (void)builder.AddColorAttachment(builder.Create<SilentTexture>("Second", target));
                    (void)builder.SetDepthAttachment(builder.Create<SilentTexture>("Depth", target));
                    builder.MarkSideEffect();
                },
                [](const PassData &, FrameGraphPassContext<SilentBackend> &) {});
        }

        graph.Compile();
        REQUIRE(graph.RecordParallel(frame));
        frame.EndFrame();
    };

    runFrame(0);
    runFrame(1);

    const i64 allocated = MemoryTracker::TotalAllocated(MemoryTag::Rendering);

    runFrame(2);
    runFrame(3);

    REQUIRE(allocated == MemoryTracker::TotalAllocated(MemoryTag::Rendering));
}

// ===========================================================================================
// What the API refuses to let a pass do
// ===========================================================================================

namespace {

    /** @brief Whether a callable can be the body of a pass. `AddPass` needs a plain function pointer, so it must
     * convert to one. This is a concept, so that a test can check the opposite without failing to compile. */
    template <typename TExecute, typename TPassData>
    concept UsableAsPassBody = std::convertible_to<TExecute, void (*)(const TPassData &, FrameGraphPassContext<Backend> &)>;

    struct ProbeData {
        TargetHandle Target;
    };

    /** @brief Stands for something that the body of a pass could try to capture. */
    inline i32 gCounter = 0;

} // namespace

TEST_CASE("FrameGraph - A capturing pass body is not a pass body", "[framegraph][typing]") {
    // AddPass checks this with a static_assert, which a test can't trigger without failing to compile. A lambda that
    // captures something can't become a function pointer. The body of a pass therefore can't share captured state with
    // other threads in RecordParallel, or use a captured reference after its frame has ended.
    const auto captureless = [](const ProbeData &, FrameGraphPassContext<Backend> &) { ++gCounter; };
    const auto capturing = [&](const ProbeData &, FrameGraphPassContext<Backend> &) { ++gCounter; };

    STATIC_REQUIRE(UsableAsPassBody<decltype(captureless), ProbeData>);
    STATIC_REQUIRE_FALSE(UsableAsPassBody<decltype(capturing), ProbeData>);
}

TEST_CASE("FrameGraph - A pass cannot drive a resource's lifetime", "[framegraph][typing]") {
    // No function returns a resource that can be changed. A pass only gets a const reference, and `Acquire` can't be
    // called through that.
    STATIC_REQUIRE(std::is_same_v<decltype(std::declval<const FrameGraphResources<Backend> &>().Get(std::declval<TargetHandle>())), const Texture &>);
    STATIC_REQUIRE(std::is_same_v<decltype(std::declval<FrameGraph<Backend> &>().GetResource(std::declval<TargetHandle>())), const Texture &>);
    STATIC_REQUIRE(Acquirable<Texture, Backend>);
    STATIC_REQUIRE_FALSE(Acquirable<const Texture, Backend>);
}

TEST_CASE("TransientRegistry - A frame costs no descriptor queries at all", "[framegraph][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    // The fixture registered two descriptors, so the backend was asked twice for memory requirements. It must never be
    // asked again.
    const u32 afterRegistration = fixture.Dev.Context().MemoryQueries();

    REQUIRE(afterRegistration == 2);

    // Registering the same descriptor again must return the same id, without asking the backend.
    REQUIRE(fixture.Dev.GetTransientRegistry().Register(TARGET_DESCRIPTOR) == fixture.Target);
    REQUIRE(fixture.Dev.Context().MemoryQueries() == afterRegistration);

    struct PassData {
    public:
        TargetHandle Target;
        ScratchHandle Scratch;
    };

    const auto runFrame = [&fixture, &graph]() {
        fixture.Dev.Transients().ResetFrame();

        graph.AddPass<PassData>(
            "Produce",
            [&fixture](FrameGraph<Backend>::Builder &builder, PassData &data) {
                data.Target = builder.Create<Texture>("Target", fixture.Target);
                data.Scratch = builder.Create<Buffer>("Scratch", fixture.Scratch);
                builder.MarkSideEffect();
            },
            [](const PassData &, FrameGraphPassContext<Backend> &) {});

        graph.Compile();
        REQUIRE(graph.Execute(fixture.Frame));
        graph.Reset();
    };

    for (u32 frame = 0; frame < 16; ++frame) {
        runFrame();
    }

    // Sixteen frames have each acquired two resources, but the backend wasn't asked again, because the registry already
    // has the results.
    REQUIRE(fixture.Dev.Context().MemoryQueries() == afterRegistration);

    // The pool must also have used the same image and the same buffer in all sixteen frames.
    REQUIRE(fixture.Dev.Transients().GetStatistics().ImagesCreatedThisFrame == 0);
    REQUIRE(fixture.Dev.Context().ImagesCreated() == 1);
    REQUIRE(fixture.Dev.Context().BuffersCreated() == 1);
}
