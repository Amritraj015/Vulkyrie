#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.support.mock_backend;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace {

    constexpr TextureDescriptor SOME_TEXTURE{ .Extents = Extent3D{ 1920, 1080, 1 } };
    constexpr TextureDescriptor OTHER_TEXTURE{ .Extents = Extent3D{ 256, 256, 1 } };
    constexpr BufferDescriptor SOME_BUFFER{ .Size = 4096 };

    struct Fixture final {
        DeviceCreationInfo Info{
            .ApplicationInfo = { "TransientPoolTests", { 1, 0, 0 } },
            .MaxBuffers = 64,
            .MaxTransientBuffers = 64,
            .MaxTextures = 16,
            .MaxTransientTextures = 16,
        };
        MockContext Context{ Info };
        DeletionQueue<MockBackend> Deletion{ Context, Info };
        TransientRegistry<MockBackend> Registry{ Context, 8, 8 };
        TransientPool<MockBackend> Pool{ Context, Registry, Deletion, 8, 8 };

        // Register each descriptor once, as the renderer does when it starts. Each Acquire below then only needs an
        // array index.
        TransientTextureID SomeTexture = Registry.Register(SOME_TEXTURE);
        TransientTextureID OtherTexture = Registry.Register(OTHER_TEXTURE);
        TransientBufferID SomeBuffer = Registry.Register(SOME_BUFFER);
    };

    constexpr ResourceUsage DRAWN_INTO{ .Stages = PipelineStage::ColorAttachmentOutput,
                                        .Access = AccessFlags::ColorAttachmentWrite,
                                        .Layout = ImageLayout::ColorAttachment };
    constexpr ResourceUsage SAMPLED{ .Stages = PipelineStage::FragmentShader, .Access = AccessFlags::ShaderSampledRead, .Layout = ImageLayout::ShaderReadOnly };
    constexpr ResourceUsage FILLED{ .Stages = PipelineStage::ComputeShader, .Access = AccessFlags::ShaderStorageWrite };
    constexpr ResourceUsage DRAWN_FROM{ .Stages = PipelineStage::DrawIndirect, .Access = AccessFlags::IndirectCommandRead };

} // namespace

TEST_CASE("TransientPool - two disjoint lifetimes in the same frame share one resource", "[transientpool]") {
    Fixture fixture;

    const auto first = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });
    const auto second = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } });

    REQUIRE(first.Image.Id == second.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 1);
    REQUIRE(fixture.Pool.GetStatistics().ImagesCreatedThisFrame == 1);
}

TEST_CASE("TransientPool - overlapping lifetimes in the same frame get distinct resources", "[transientpool]") {
    Fixture fixture;

    const auto first = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 } });
    const auto second = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 7 } });

    REQUIRE(first.Image.Id != second.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 2);
    REQUIRE(fixture.Pool.GetStatistics().ImagesCreatedThisFrame == 2);
}

TEST_CASE("TransientPool - a third request slots into whichever earlier entry is free", "[transientpool]") {
    Fixture fixture;

    // A [0,5] and B [2,7] overlap, so they need different resources. C [6,8] overlaps with B but not with A, so C must
    // use the resource of A again.
    const auto a = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 } });
    const auto b = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 7 } });
    const auto c = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 6, .LastUse = 8 } });

    REQUIRE(a.Image.Id != b.Image.Id);
    REQUIRE(c.Image.Id == a.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 2);
}

TEST_CASE("TransientPool - a different descriptor never reuses another descriptor's entry", "[transientpool]") {
    Fixture fixture;

    const auto first = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    const auto second = fixture.Pool.Acquire(fixture.OtherTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } });

    REQUIRE(first.Image.Id != second.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 2);
}

TEST_CASE("TransientPool - ResetFrame lets a new frame reuse an entry regardless of last frame's interval", "[transientpool]") {
    Fixture fixture;

    const auto frame1 = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 10, .LastUse = 20 } });
    fixture.Pool.ResetFrame();

    // This lifetime belongs to another frame, so it must not be compared with [10,20] of the first frame. The image
    // must be used again.
    const auto frame2 = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });

    REQUIRE(frame1.Image.Id == frame2.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 1);
    REQUIRE(fixture.Pool.GetStatistics().ImagesCreatedThisFrame == 0);
}

TEST_CASE("TransientPool - buffers reuse the same way images do", "[transientpool]") {
    Fixture fixture;

    const auto first = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });
    const auto second = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } });

    REQUIRE(first.Buffer.Id == second.Buffer.Id);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
    REQUIRE(fixture.Pool.GetStatistics().BuffersCreatedThisFrame == 1);
}

TEST_CASE("TransientPool - a failed create returns nothing and is tried again", "[transientpool]") {
    Fixture fixture;
    fixture.Context.FailResourceCreates = true;

    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } }).Image.Valid());
    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } }).Buffer.Valid());
    REQUIRE(fixture.Pool.GetStatistics().ImagesCreatedThisFrame == 0);
    REQUIRE(fixture.Pool.GetStatistics().BuffersCreatedThisFrame == 0);

    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.GetStatistics().ImageCount == 0);
    REQUIRE(fixture.Pool.GetStatistics().BufferCount == 0);

    fixture.Context.FailResourceCreates = false;

    const auto image = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });
    const auto buffer = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });

    REQUIRE(image.Image.Valid());
    REQUIRE_FALSE(image.RequiresDiscard);
    REQUIRE(buffer.Buffer.Valid());
    REQUIRE_FALSE(buffer.RequiresDiscard);
}

TEST_CASE("TransientPool - ResetFrame frees what eight frames in a row didn't take", "[transientpool]") {
    Fixture fixture;

    (void)fixture.Pool.Acquire(fixture.SomeTexture);
    (void)fixture.Pool.Acquire(fixture.SomeBuffer);
    // Only `ResetFrame` updates the statistics.
    REQUIRE(fixture.Pool.GetStatistics().ImageCount == 0);

    // The following frames use another descriptor or nothing at all.
    const bool takesOther = GENERATE(true, false);
    CAPTURE(takesOther);

    for (u32 unusedFrames = 0; unusedFrames < 8; ++unusedFrames) {
        CAPTURE(unusedFrames);
        fixture.Pool.ResetFrame();
        REQUIRE(fixture.Pool.GetStatistics().ImageCount == (takesOther && unusedFrames > 0 ? 2 : 1));
        REQUIRE(fixture.Pool.GetStatistics().BufferCount == 1);

        if (takesOther) {
            (void)fixture.Pool.Acquire(fixture.OtherTexture);
        }
    }

    REQUIRE(fixture.Deletion.PendingCount() == 0);

    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.GetStatistics().ImageCount == (takesOther ? 1 : 0));
    REQUIRE(fixture.Pool.GetStatistics().BufferCount == 0);

    // The GPU may still use the images and buffers, so they must wait before they are destroyed.
    REQUIRE(fixture.Deletion.PendingCount() == 2);
    REQUIRE(fixture.Context.DestroyedImages.empty());

    // A new request must get a new image.
    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.SomeTexture).RequiresDiscard);
}

TEST_CASE("TransientPool - Bytes is the memory of everything in the pool, used or not", "[transientpool]") {
    Fixture fixture;

    // The textures of the fixture have no format, so they don't need any memory.
    const TransientTextureID small = fixture.Registry.Register(TextureDescriptor{ .Extents = Extent3D{ 16, 8, 1 }, .Format = Format::RGBA8Unorm });
    const TransientTextureID large = fixture.Registry.Register(TextureDescriptor{ .Extents = Extent3D{ 64, 32, 1 }, .Format = Format::RGBA8Unorm });
    constexpr u64 smallBytes = 16 * 8 * 4;
    constexpr u64 largeBytes = 64 * 32 * 4;
    constexpr u64 bufferBytes = SOME_BUFFER.Size;

    const TransientPool<MockBackend>::Stats &stats = fixture.Pool.GetStatistics();
    REQUIRE(stats.Bytes == 0);

    fixture.Context.FailResourceCreates = true;
    (void)fixture.Pool.Acquire(small);
    (void)fixture.Pool.Acquire(fixture.SomeBuffer);
    REQUIRE(stats.Bytes == 0);
    fixture.Context.FailResourceCreates = false;

    // The second request gets the image of the first one. The third one overlaps with both, so it needs its own image.
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    REQUIRE(stats.Bytes == smallBytes);
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } });
    REQUIRE(stats.Bytes == smallBytes);
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 1, .LastUse = 2 } });
    REQUIRE(stats.Bytes == 2 * smallBytes);

    (void)fixture.Pool.Acquire(large);
    (void)fixture.Pool.Acquire(fixture.SomeBuffer);
    REQUIRE(stats.Bytes == 2 * smallBytes + largeBytes + bufferBytes);

    // An image that isn't used still counts until the pool frees it.
    for (u32 unusedFrames = 0; unusedFrames < 8; ++unusedFrames) {
        CAPTURE(unusedFrames);
        fixture.Pool.ResetFrame();
        (void)fixture.Pool.Acquire(large);
        REQUIRE(stats.Bytes == 2 * smallBytes + largeBytes + bufferBytes);
    }

    fixture.Pool.ResetFrame();
    REQUIRE(stats.Bytes == largeBytes);

    (void)fixture.Pool.Acquire(fixture.SomeBuffer);
    REQUIRE(stats.Bytes == largeBytes + bufferBytes);
}

TEST_CASE("TransientPool - ResetFrame keeps what is still being taken", "[transientpool]") {
    Fixture fixture;

    // Use an image and a buffer in every frame, and another image only in every eighth frame. That is the longest pause
    // after which the pool still keeps an image.
    for (u32 frame = 0; frame < 33; ++frame) {
        CAPTURE(frame);
        (void)fixture.Pool.Acquire(fixture.SomeTexture);
        (void)fixture.Pool.Acquire(fixture.SomeBuffer);

        if (0 == frame % 8) {
            (void)fixture.Pool.Acquire(fixture.OtherTexture);
        }

        fixture.Pool.ResetFrame();
        REQUIRE(fixture.Pool.GetStatistics().ImageCount == 2);
        REQUIRE(fixture.Pool.GetStatistics().BufferCount == 1);
    }

    REQUIRE(fixture.Context.ImagesCreated() == 2);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
    REQUIRE(fixture.Deletion.PendingCount() == 0);
}

TEST_CASE("TransientPool - Taking one resource several times in a frame doesn't hide an unused one", "[transientpool]") {
    Fixture fixture;

    (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    (void)fixture.Pool.Acquire(fixture.OtherTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });

    // There are two requests in each frame and two images in the pool, but both requests use the same image.
    for (u32 frame = 0; frame < 9; ++frame) {
        fixture.Pool.ResetFrame();
        (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
        (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } });
    }

    REQUIRE(fixture.Pool.GetStatistics().ImageCount == 1);
    REQUIRE(fixture.Context.ImagesCreated() == 2);
    REQUIRE(fixture.Deletion.PendingCount() == 1);
}

TEST_CASE("TransientPool - What is left can still be found after something was freed", "[transientpool]") {
    Fixture fixture;
    const TransientRequest overlapping{ .Lifetime = { .FirstUse = 0, .LastUse = 5 } };

    // Acquire three images of one kind, and one image of another kind in between that isn't used again.
    const u32 first = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    (void)fixture.Pool.Acquire(fixture.OtherTexture, overlapping);
    const u32 second = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    const u32 third = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;

    for (u32 frame = 0; frame < 10; ++frame) {
        CAPTURE(frame);
        fixture.Pool.ResetFrame();

        std::set<u32> taken;
        for (u32 i = 0; i < 3; ++i) {
            taken.insert(fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id);
        }

        REQUIRE(taken == std::set<u32>{ first, second, third });
    }

    REQUIRE(fixture.Pool.GetStatistics().ImageCount == 3);
    REQUIRE(fixture.Context.ImagesCreated() == 4);
}

TEST_CASE("TransientPool - Only a freshly created resource needs no discard", "[transientpool]") {
    Fixture fixture;

    // The pool has just created this image, so there are no old contents to discard.
    const auto fresh = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });

    REQUIRE_FALSE(fresh.RequiresDiscard);

    // This request uses the image again in the same frame. The image still contains the pixels of the first resource,
    // so a pass that blends into it must discard them first.
    const auto reused = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } });

    REQUIRE(reused.Image.Id == fresh.Image.Id);
    REQUIRE(reused.RequiresDiscard);

    // In the next frame, the image still contains the pixels of the previous frame, which must be discarded too.
    fixture.Pool.ResetFrame();

    const auto nextFrame = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });

    REQUIRE(nextFrame.Image.Id == fresh.Image.Id);
    REQUIRE(nextFrame.RequiresDiscard);
}

TEST_CASE("TransientPool - A new resource has no last usage", "[transientpool]") {
    Fixture fixture;

    // LastUsage must describe the previous user of the resource. The FinalUsage of this request is only meant for the
    // next user, so it must not be returned here.
    const auto image = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 }, .FinalUsage = SAMPLED });
    const auto overlapping = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 1, .LastUse = 3 }, .FinalUsage = SAMPLED });
    const auto buffer = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 }, .FinalUsage = FILLED });

    REQUIRE(fixture.Context.ImagesCreated() == 2);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
    REQUIRE(image.LastUsage == ResourceUsage{});
    REQUIRE(overlapping.LastUsage == ResourceUsage{});
    REQUIRE(buffer.LastUsage == ResourceUsage{});
}

TEST_CASE("TransientPool - A failed create has no last usage and leaves none behind", "[transientpool]") {
    Fixture fixture;
    fixture.Context.FailResourceCreates = true;

    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 }, .FinalUsage = SAMPLED }).LastUsage ==
            ResourceUsage{});
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 }, .FinalUsage = FILLED }).LastUsage ==
            ResourceUsage{});

    fixture.Context.FailResourceCreates = false;

    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } }).LastUsage == ResourceUsage{});
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } }).LastUsage == ResourceUsage{});
}

TEST_CASE("TransientPool - A resource reused within a frame carries its last usage", "[transientpool]") {
    Fixture fixture;

    (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED });
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = FILLED });

    const auto secondImage =
        fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_INTO });
    const auto secondBuffer =
        fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_FROM });

    // The third user must wait for the second one, and not for the first one.
    const auto thirdImage = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 4, .LastUse = 5 }, .FinalUsage = SAMPLED });
    const auto thirdBuffer = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 4, .LastUse = 5 }, .FinalUsage = FILLED });

    REQUIRE(fixture.Context.ImagesCreated() == 1);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
    REQUIRE(secondImage.LastUsage == SAMPLED);
    REQUIRE(secondBuffer.LastUsage == FILLED);
    REQUIRE(thirdImage.LastUsage == DRAWN_INTO);
    REQUIRE(thirdBuffer.LastUsage == DRAWN_FROM);
}

TEST_CASE("TransientPool - A resource reused in a later frame carries its last usage", "[transientpool]") {
    Fixture fixture;

    (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED });
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = FILLED });
    fixture.Pool.ResetFrame();

    const auto nextImage = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = DRAWN_INTO });
    const auto nextBuffer = fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = DRAWN_FROM });

    REQUIRE(nextImage.LastUsage == SAMPLED);
    REQUIRE(nextBuffer.LastUsage == FILLED);

    // Frames in which the resources aren't used must not change their last usage.
    fixture.Pool.ResetFrame();
    fixture.Pool.ResetFrame();

    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == DRAWN_INTO);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == DRAWN_FROM);
    REQUIRE(fixture.Context.ImagesCreated() == 1);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
}

TEST_CASE("TransientPool - Each resource carries its own last usage", "[transientpool]") {
    Fixture fixture;

    const auto sampled = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 }, .FinalUsage = SAMPLED });
    const auto drawnInto = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 }, .FinalUsage = DRAWN_INTO });
    fixture.Pool.ResetFrame();

    const auto first = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 } });
    const auto second = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 5 } });

    // The pool may return the two images in any order, so match them by their ids.
    REQUIRE(first.Image.Id != second.Image.Id);
    REQUIRE(fixture.Context.ImagesCreated() == 2);

    for (const auto &reused : { first, second }) {
        REQUIRE((reused.Image.Id == sampled.Image.Id || reused.Image.Id == drawnInto.Image.Id));
        REQUIRE(reused.LastUsage == (reused.Image.Id == sampled.Image.Id ? SAMPLED : DRAWN_INTO));
    }
}

TEST_CASE("TransientPool - A user without a usage keeps the one before it", "[transientpool]") {
    Fixture fixture;

    (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED });
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = FILLED });

    // Acquire each of them without a final usage, once in the same frame and once in the next frame.
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } }).LastUsage == SAMPLED);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } }).LastUsage == FILLED);
    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == SAMPLED);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == FILLED);

    // The users before this one didn't declare a usage, so no barrier waits for them. This user must still wait for the
    // first one.
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_INTO }).LastUsage ==
            SAMPLED);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_FROM }).LastUsage ==
            FILLED);
    REQUIRE(fixture.Context.ImagesCreated() == 1);
    REQUIRE(fixture.Context.BuffersCreated() == 1);
}

TEST_CASE("TransientPool - Failed lasts until the next frame", "[transientpool]") {
    Fixture fixture;
    REQUIRE_FALSE(fixture.Pool.Failed());

    (void)fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    REQUIRE_FALSE(fixture.Pool.Failed());

    fixture.Context.FailResourceCreates = true;

    SECTION("an image") {
        (void)fixture.Pool.Acquire(fixture.OtherTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    }

    SECTION("a buffer") {
        (void)fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    }

    REQUIRE(fixture.Pool.Failed());

    // A later request that succeeds must not reset the failure, because it needed no new memory.
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } }).Image.Valid());
    REQUIRE(fixture.Pool.Failed());

    fixture.Pool.ResetFrame();
    REQUIRE_FALSE(fixture.Pool.Failed());
}

TEST_CASE("TransientPool - whoever reuses a resource from a failed frame waits for all earlier work", "[transientpool]") {
    constexpr ResourceUsage EVERYTHING{ .Stages = PipelineStage::AllCommands, .Access = AccessFlags::MemoryRead | AccessFlags::MemoryWrite };

    Fixture fixture;
    const TransientRequest early{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED };
    const TransientRequest late{ .Lifetime = { .FirstUse = 2, .LastUse = 3 }, .FinalUsage = DRAWN_FROM };

    // Two images of the same kind and a buffer are used normally.
    const TransientRequest overlapping{ .Lifetime = { .FirstUse = 0, .LastUse = 3 }, .FinalUsage = DRAWN_INTO };
    const u32 taken = fixture.Pool.Acquire(fixture.SomeTexture, early).Image.Id;
    const u32 spare = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, early);
    fixture.Pool.ResetFrame();

    // The next frame acquires one of the images before the failure, and the buffer after it.
    const u32 first = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    REQUIRE((first == taken || first == spare));
    fixture.Context.FailResourceCreates = true;
    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.OtherTexture, early).Image.Valid());
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, late);
    fixture.Context.FailResourceCreates = false;
    fixture.Pool.ResetFrame();

    // The failed frame didn't acquire this image, so its last usage is still correct.
    for (u32 i = 0; i < 2; ++i) {
        const auto image = fixture.Pool.Acquire(fixture.SomeTexture, overlapping);
        REQUIRE(image.RequiresDiscard);
        REQUIRE(image.LastUsage == (image.Image.Id == first ? EVERYTHING : (image.Image.Id == taken ? SAMPLED : DRAWN_INTO)));
    }

    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, late).LastUsage == EVERYTHING);

    // After they were used once, their last usage must be correct again.
    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, overlapping).LastUsage == DRAWN_INTO);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, late).LastUsage == DRAWN_FROM);
}

TEST_CASE("TransientPool - A dropped frame counts as failed", "[transientpool]") {
    constexpr ResourceUsage EVERYTHING{ .Stages = PipelineStage::AllCommands, .Access = AccessFlags::MemoryRead | AccessFlags::MemoryWrite };

    Fixture fixture;
    const TransientRequest request{ .Lifetime = { .FirstUse = 0, .LastUse = 1 }, .FinalUsage = SAMPLED };

    (void)fixture.Pool.Acquire(fixture.SomeTexture, request);
    fixture.Pool.DropFrame();
    REQUIRE(fixture.Pool.Failed());

    fixture.Pool.ResetFrame();
    REQUIRE_FALSE(fixture.Pool.Failed());
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, request).LastUsage == EVERYTHING);

    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, request).LastUsage == SAMPLED);
}
