#include <catch2/catch_test_macros.hpp>

import std;
import tests.support.mock_backend;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;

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

TEST_CASE("HashDescriptor - every sampler field changes the hash", "[rhi][resourcetypes]") {
    const SamplerDescriptor base{};

    std::array<SamplerDescriptor, 13> changed{};
    changed[0].MipLodBias = 0.5f;
    changed[1].MaxAnisotropy = 8.0f;
    changed[2].MinLod = 1.0f;
    changed[3].MaxLod = 4.0f;
    changed[4].MinFilter = Filter::Nearest;
    changed[5].MagFilter = Filter::Nearest;
    changed[6].MipmapMode = MipmapMode::Nearest;
    changed[7].AddressU = AddressMode::ClampToEdge;
    changed[8].AddressV = AddressMode::ClampToEdge;
    changed[9].AddressW = AddressMode::ClampToEdge;
    changed[10].BorderColor = BorderColor::OpaqueWhite;
    changed[11].CompareOp = CompareOp::Less;
    changed[12].CompareEnable = true;

    REQUIRE(HashDescriptor(SamplerDescriptor{ base }) == HashDescriptor(base));

    std::set<u64> hashes{ HashDescriptor(base) };

    for (usize i = 0; i < changed.size(); ++i) {
        CAPTURE(i);
        CHECK(hashes.insert(HashDescriptor(changed[i])).second);
    }
}
