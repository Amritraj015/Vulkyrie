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

        // Registered once, the way a renderer registers at setup; every acquire below is then an array index.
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

    // A [0,5] and B [2,7] overlap, so they get distinct resources; C [6,8] only overlaps A's interval
    // (its own [0,5] already ended before 6), so C must reuse A's resource, not B's.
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

    // A low interval that would have overlapped frame 1's [10,20] must still reuse the entry, because it
    // belongs to a new frame's execution order and frame 1's interval no longer applies.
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
    REQUIRE(fixture.Pool.GetStatistics().ImageCount == 0); // Only `ResetFrame` updates the counts.

    // The frames that follow take something else, or nothing at all.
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

    // The GPU may still use them, so they only wait for their turn.
    REQUIRE(fixture.Deletion.PendingCount() == 2);
    REQUIRE(fixture.Context.DestroyedImages.empty());

    // Whoever needs one again gets a new one.
    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.SomeTexture).RequiresDiscard);
}

TEST_CASE("TransientPool - Bytes is the memory of everything in the pool, used or not", "[transientpool]") {
    Fixture fixture;

    // The fixture's textures have no format, so they take no memory.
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

    // The second user gets the first one's image. The third needs its own, because it overlaps with both.
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } });
    REQUIRE(stats.Bytes == smallBytes);
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } });
    REQUIRE(stats.Bytes == smallBytes);
    (void)fixture.Pool.Acquire(small, TransientRequest{ .Lifetime = { .FirstUse = 1, .LastUse = 2 } });
    REQUIRE(stats.Bytes == 2 * smallBytes);

    (void)fixture.Pool.Acquire(large);
    (void)fixture.Pool.Acquire(fixture.SomeBuffer);
    REQUIRE(stats.Bytes == 2 * smallBytes + largeBytes + bufferBytes);

    // What nobody takes again still counts, until the pool frees it.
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

    // Every frame, and only every eighth frame, which is the longest break that something survives.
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

    // Two uses in each frame, as many as there are images, but both of the same image.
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

    // Three of one kind with one of another in the middle, which nobody takes again.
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

    // Nothing has ever been in a resource the pool just made, so there is nothing to throw away.
    const auto fresh = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });

    REQUIRE_FALSE(fresh.RequiresDiscard);

    // Reused within the frame: the image still holds the first resource's pixels, which a pass that blends rather
    // than fully overwrites has to be told about.
    const auto reused = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 3, .LastUse = 5 } });

    REQUIRE(reused.Image.Id == fresh.Image.Id);
    REQUIRE(reused.RequiresDiscard);

    // Reused across frames carries last frame's contents, which is equally not this resource's data.
    fixture.Pool.ResetFrame();

    const auto nextFrame = fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 2 } });

    REQUIRE(nextFrame.Image.Id == fresh.Image.Id);
    REQUIRE(nextFrame.RequiresDiscard);
}

TEST_CASE("TransientPool - A new resource has no last usage", "[transientpool]") {
    Fixture fixture;

    // The new resource's own final usage is for its next user, so it must not come back here.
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

    // The third user waits for the second, not for the first.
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

    // A frame in which nobody takes them changes nothing.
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

    // Which of the two images comes back first is the pool's choice, so match them by id.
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

    // One such user in the same frame, and one in the next.
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } }).LastUsage == SAMPLED);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 2, .LastUse = 3 } }).LastUsage == FILLED);
    fixture.Pool.ResetFrame();
    REQUIRE(fixture.Pool.Acquire(fixture.SomeTexture, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == SAMPLED);
    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, TransientRequest{ .Lifetime = { .FirstUse = 0, .LastUse = 1 } }).LastUsage == FILLED);

    // Neither planned a barrier, so the next user still has to wait for the first one.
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

    // One that needs no new memory doesn't make up for it.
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

    // Two images of one kind and a buffer, all used normally.
    const TransientRequest overlapping{ .Lifetime = { .FirstUse = 0, .LastUse = 3 }, .FinalUsage = DRAWN_INTO };
    const u32 taken = fixture.Pool.Acquire(fixture.SomeTexture, early).Image.Id;
    const u32 spare = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, early);
    fixture.Pool.ResetFrame();

    // The next frame takes one of the images before the failure and the buffer after it.
    const u32 first = fixture.Pool.Acquire(fixture.SomeTexture, overlapping).Image.Id;
    REQUIRE((first == taken || first == spare));
    fixture.Context.FailResourceCreates = true;
    REQUIRE_FALSE(fixture.Pool.Acquire(fixture.OtherTexture, early).Image.Valid());
    (void)fixture.Pool.Acquire(fixture.SomeBuffer, late);
    fixture.Context.FailResourceCreates = false;
    fixture.Pool.ResetFrame();

    // The image that the failed frame didn't take keeps its real last use.
    for (u32 i = 0; i < 2; ++i) {
        const auto image = fixture.Pool.Acquire(fixture.SomeTexture, overlapping);
        REQUIRE(image.RequiresDiscard);
        REQUIRE(image.LastUsage == (image.Image.Id == first ? EVERYTHING : (image.Image.Id == taken ? SAMPLED : DRAWN_INTO)));
    }

    REQUIRE(fixture.Pool.Acquire(fixture.SomeBuffer, late).LastUsage == EVERYTHING);

    // Once somebody has used them, everything is normal again.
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
