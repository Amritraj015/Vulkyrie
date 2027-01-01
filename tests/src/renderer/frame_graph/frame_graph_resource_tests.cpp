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

    /** @brief A graph fixture with the two descriptors these tests use already registered, the way a renderer
     * registers at setup. Everything per-frame then declares by id. */
    template <RendererBackend B> struct ResourceFixtureFor final : GraphFixtureFor<B> {
        TransientTextureID Target = this->Dev.GetTransientRegistry().Register(TARGET_DESCRIPTOR);
        TransientBufferID Scratch = this->Dev.GetTransientRegistry().Register(SCRATCH_DESCRIPTOR);
    };

    using ResourceFixture = ResourceFixtureFor<Backend>;

    /** @brief The fixture on a backend that shares memory. Its graphs can only be compiled: `FrameGraphTexture` and
     * `FrameGraphBuffer` can't be placed in shared memory yet, and assert when they're acquired. */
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
    // The end-to-end claim: the graph derives lifetimes while compiling, hands them to the resource type at
    // acquire time, and the pool turns two same-descriptor requests with disjoint intervals into one image.
    //
    // Three stages, not two: a stage that reads its predecessor's output keeps that output live through its own
    // pass, so consecutive stages always overlap. Only Stage0 and Stage2 are genuinely disjoint.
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

    // Stage0's texture died at the end of Stage1, so this one can take it over.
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

    // Two images for three textures. The pool only reaches that answer because the graph told it the intervals;
    // without them every request looks live-forever and each texture gets its own image.
    REQUIRE(fixture.Dev.Transients().GetStatistics().ImagesCreatedThisFrame == 2);
    REQUIRE(fixture.Dev.Context().ImagesCreated() == 2);
}

TEST_CASE("FrameGraphTexture - Disjoint lifetimes share bytes in the memory plan", "[framegraph][aliasing][resources]") {
    // The same three stages on a backend that shares memory. Its byte-packing plan agrees with the pool on which pair can share.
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
    // The control for the test above: same descriptors, but both textures are live at once, so the pool must not
    // hand the same image to both.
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

    // Reading both at once is what forces their lifetimes to overlap.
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

    // The mock context hands out ids from one, so a non-zero id means the pass saw a real acquisition rather than
    // a default-constructed handle.
    REQUIRE(boundImageId == 1);
}

TEST_CASE("FrameGraphTexture - A barrier names the pooled image", "[framegraph][barriers][resources]") {
    // Entries count from 0 and pooled images from 1, and the last texture gets the first one's image back. So a
    // barrier that named its entry would print another number for every one of these.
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

    // Image 1 again: its old contents go, once Stage1 has finished sampling them.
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

    // The graph's only entry is 0, and the first pooled buffer is 1.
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

    // Both are new in the first frame, so there is nothing to wait for.
    REQUIRE(fixture.BarrierBatches()[0] == "Batch(2):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                                               BufferTransition(1, PipelineStage::None, PipelineStage::ComputeShader));
    REQUIRE(fixture.BarrierBatches()[1] == writeToRead);

    // The second frame gets the same two, and waits for the last pass of the first frame that used them.
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(2):" + Transition(1, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED.Stages) +
                                               BufferTransition(1, PipelineStage::DrawIndirect, PipelineStage::ComputeShader));
    REQUIRE(fixture.BarrierBatches()[3] == writeToRead);
}

TEST_CASE("FrameGraphTexture - A reused image waits for its real last user, not for a texture that died earlier in the frame",
          "[framegraph][barriers][resources]") {
    // The second texture starts after the first one's last use, so the two could share bytes. Without memory sharing they
    // don't: the second one gets the image it had in the frame before, which a compute pass sampled last.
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

    // New in the first frame, so there is nothing to wait for.
    REQUIRE(fixture.BarrierBatches()[2] == "Batch(1):" + Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment));

    REQUIRE(fixture.BarrierBatches()[6] ==
            "Batch(1):" + Transition(2, ImageLayout::Undefined, ImageLayout::ColorAttachment) + Discard(SAMPLED_BY_COMPUTE.Stages));
}

TEST_CASE("FrameGraphTexture - Only the first barrier waits for the image's last user", "[framegraph][barriers][resources]") {
    ResourceFixture fixture;
    BarrierBatch<Backend> batch;

    const ResourceBarrier firstUse{ .Before = {}, .After = ATTACHMENT };
    const ResourceBarrier laterUse{ .Before = ATTACHMENT, .After = SAMPLED };

    // A new image: nothing to wait for, and a later barrier stays as planned.
    Texture texture;
    texture.Acquire(fixture.Target, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED }, {}, fixture.Context);
    texture.AppendBarrier(firstUse, batch);
    texture.AppendBarrier(laterUse, batch);

    // The same image, taken by a second texture later in the frame.
    Texture reused;
    reused.Acquire(fixture.Target, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = SAMPLED }, {}, fixture.Context);
    reused.AppendBarrier(firstUse, batch);
    reused.AppendBarrier(laterUse, batch);

    REQUIRE(fixture.Dev.Context().ImagesCreated() == 1);
    REQUIRE(batch.BufferBarriers.empty());
    REQUIRE(batch.ImageBarriers.size() == 4);

    REQUIRE(batch.ImageBarriers[0].Before == ResourceUsage{});
    REQUIRE(batch.ImageBarriers[1].Before == ATTACHMENT);

    // The last user's stages and access, but no layout, which is what drops the old contents.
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

    // A new buffer: nothing to wait for, and a later barrier stays as planned.
    Buffer buffer;
    buffer.Acquire(fixture.Scratch, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = DRAWN_FROM }, {}, fixture.Context);
    buffer.AppendBarrier(firstUse, batch);
    buffer.AppendBarrier(laterUse, batch);

    // The same buffer, taken by a second one later in the frame.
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

    // The graph hands both back: they are still there after the frame.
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

        // The caller's own work comes first, and stays if only memory is missing.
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

    // Until the pool only has the first of the two textures.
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

        // The pass didn't run, but nothing culled it.
        REQUIRE(graph.GetStatistics().PassesDeclared == 1);
        REQUIRE(graph.GetStatistics().PassesCulled == 0);

        // The history texture is in its final state already.
        REQUIRE(commands == std::vector<std::string>{ "Begin",
                                                      "Upload",
                                                      "Batch(1):" + Transition(7, ImageLayout::Undefined, ImageLayout::Present) +
                                                          Discard(PipelineStage::ColorAttachmentOutput),
                                                      "End" });
    }

    fixture.Dev.Context().FailResourceCreates = false;

    // The first texture was handed out in the failed frames, so nobody knows its real last use anymore. The second one is new.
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

    /** @brief A pass body that only shows where it ran. */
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

    // Drawing into an image makes a new version, as `Write` does.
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

    // Nothing comes after the last pass that draws into them.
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

    // The second frame shows that nothing is left of the first one's attachments.
    for (u32 frameIndex = 0; frameIndex < 2; ++frameIndex) {
        graph.Reset();
        device.Transients().ResetFrame();
        frame.BeginFrame(frameIndex);

        Commands expected;

        for (u32 pass = 0; pass < PASS_COUNT; ++pass) {
            // 0 to 3 color attachments, with depth in every other group of four passes. The images' ids and size name the pass.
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

            // A culled pass's attachments lie between those of its neighbors.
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
    // Its command list does nothing. The one of `MockBackend` allocates text for every command.
    using SilentBackend = RendererTests::MockParallelBackend;
    using SilentTexture = FrameGraphTexture<SilentBackend>;

    struct PassData {};

    Device<SilentBackend> device{ DeviceCreationInfo{} };
    FrameContext<SilentBackend> frame{ device.Context(), 0, 8, 0 };
    REQUIRE(StatusCode::Successful == frame.Initialize());

    // Fewer passes than are added, so the lists must grow in the first frame.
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

    /** @brief Whether a callable is accepted as a pass body, i.e. whether it converts to the plain function pointer
     * `AddPass` requires. Named so the check is a concept substitution rather than a hard error. */
    template <typename TExecute, typename TPassData>
    concept UsableAsPassBody = std::convertible_to<TExecute, void (*)(const TPassData &, FrameGraphPassContext<Backend> &)>;

    struct ProbeData {
        TargetHandle Target;
    };

    /** @brief Stand-in for the state a pass body might be tempted to capture. */
    inline i32 gCounter = 0;

} // namespace

TEST_CASE("FrameGraph - A capturing pass body is not a pass body", "[framegraph][typing]") {
    // The rule AddPass enforces with a static_assert, checked here without having to fail a compile: a body that
    // captures cannot become a function pointer, so it cannot be stored, so it cannot race under RecordParallel or
    // dangle past the frame that declared it.
    const auto captureless = [](const ProbeData &, FrameGraphPassContext<Backend> &) { ++gCounter; };
    const auto capturing = [&](const ProbeData &, FrameGraphPassContext<Backend> &) { ++gCounter; };

    STATIC_REQUIRE(UsableAsPassBody<decltype(captureless), ProbeData>);
    STATIC_REQUIRE_FALSE(UsableAsPassBody<decltype(capturing), ProbeData>);
}

TEST_CASE("FrameGraph - A pass cannot drive a resource's lifetime", "[framegraph][typing]") {
    // Both halves of the door being shut. There is no mutable resource accessor to reach at all, and what a pass
    // does get is a const reference, through which the non-const `Acquire` is unreachable.
    STATIC_REQUIRE(std::is_same_v<decltype(std::declval<const FrameGraphResources<Backend> &>().Get(std::declval<TargetHandle>())), const Texture &>);
    STATIC_REQUIRE(std::is_same_v<decltype(std::declval<FrameGraph<Backend> &>().GetResource(std::declval<TargetHandle>())), const Texture &>);
    STATIC_REQUIRE(Acquirable<Texture, Backend>);
    STATIC_REQUIRE_FALSE(Acquirable<const Texture, Backend>);
}

TEST_CASE("TransientRegistry - A frame costs no descriptor queries at all", "[framegraph][resources]") {
    ResourceFixture fixture;
    FrameGraph<Backend> &graph = fixture.Graph;

    // Two descriptors registered by the fixture, so two questions asked of the backend. Ever.
    const u32 afterRegistration = fixture.Dev.Context().MemoryQueries();

    REQUIRE(afterRegistration == 2);

    // Registering the same descriptor again is deduplicated to the same id and asks nothing further.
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

    // Sixteen frames, each sizing two transients for the aliasing plan and taking two from the pool. The backend
    // was not asked once: registration established the answer, and everything since has been an array index.
    REQUIRE(fixture.Dev.Context().MemoryQueries() == afterRegistration);

    // And the pool reused rather than creating, which is the other half of keying by id: one image and one
    // buffer served all sixteen frames.
    REQUIRE(fixture.Dev.Transients().GetStatistics().ImagesCreatedThisFrame == 0);
    REQUIRE(fixture.Dev.Context().ImagesCreated() == 1);
    REQUIRE(fixture.Dev.Context().BuffersCreated() == 1);
}
