#include <catch2/catch_test_macros.hpp>

import std;
import tests.support.mock_backend;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;

TEST_CASE("TextureDescriptor - a texture with default samples has a size", "[rhi][resourcetypes]") {
    const RendererTests::MockContext context{ DeviceCreationInfo{} };
    const TextureDescriptor descriptor{ .Extents = Extent3D{ 4, 4, 1 }, .Format = Format::RGBA8Unorm };

    REQUIRE(descriptor.Samples == SampleCount::X1);
    REQUIRE(context.GetImageMemoryRequirements(descriptor).Size == 64);
}

TEST_CASE("TextureDescriptor - no sample count means one sample", "[rhi][resourcetypes]") {
    const RendererTests::MockContext context{ DeviceCreationInfo{} };
    TextureDescriptor descriptor{ .Extents = Extent3D{ 4, 4, 1 }, .Format = Format::RGBA8Unorm, .Samples = SampleCount::None };
    REQUIRE(context.GetImageMemoryRequirements(descriptor).Size == 64);

    descriptor.Samples = SampleCount::X4;
    REQUIRE(context.GetImageMemoryRequirements(descriptor).Size == 256);
}

TEST_CASE("HashDescriptor - every texture field changes the hash", "[rhi][resourcetypes]") {
    const TextureDescriptor base{ .Extents = Extent3D{ 8, 8, 1 }, .Format = Format::RGBA8Unorm };

    std::array<TextureDescriptor, 9> changed{};
    changed.fill(base);
    changed[0].Extents.Width = 16;
    changed[1].Extents.Height = 16;
    changed[2].Extents.Depth = 2;
    changed[3].Mips = 2;
    changed[4].Layers = 6;
    changed[5].Format = Format::RGBA8Srgb;
    changed[6].Dimension = TextureDimensions::CubeMap;
    changed[7].Samples = SampleCount::X4;
    changed[8].Usage = TextureUsage::Sampled | TextureUsage::RenderTarget;

    REQUIRE(HashDescriptor(TextureDescriptor{ base }) == HashDescriptor(base));

    for (usize i = 0; i < changed.size(); ++i) {
        CAPTURE(i);
        CHECK(changed[i] != base);
        CHECK(HashDescriptor(changed[i]) != HashDescriptor(base));
    }
}
