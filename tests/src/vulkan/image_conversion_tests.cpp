module;

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] VkImageType imageTypeOf(TextureDimensions dimension) {
        const bool isCube = TextureDimensions::CubeMap == dimension || TextureDimensions::CubeMapArray == dimension;

        return ToVkImageCreateInfo(TextureDescriptor{ .Layers = isCube ? 6u : 1u, .Dimension = dimension }).imageType;
    }

    [[nodiscard]] VkImageUsageFlags usageOf(TextureUsage usage) {
        return ToVkImageCreateInfo(TextureDescriptor{ .Usage = usage }).usage;
    }

} // namespace

TEST_CASE("ToVkImageViewType - every shape has its own view type", "[vulkan][imageconversion]") {
    CHECK(ToVkImageViewType(TextureDimensions::Texture1D) == VK_IMAGE_VIEW_TYPE_1D);
    CHECK(ToVkImageViewType(TextureDimensions::Texture1DArray) == VK_IMAGE_VIEW_TYPE_1D_ARRAY);
    CHECK(ToVkImageViewType(TextureDimensions::Texture2D) == VK_IMAGE_VIEW_TYPE_2D);
    CHECK(ToVkImageViewType(TextureDimensions::Texture2DArray) == VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    CHECK(ToVkImageViewType(TextureDimensions::Texture3D) == VK_IMAGE_VIEW_TYPE_3D);
    CHECK(ToVkImageViewType(TextureDimensions::CubeMap) == VK_IMAGE_VIEW_TYPE_CUBE);
    CHECK(ToVkImageViewType(TextureDimensions::CubeMapArray) == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY);
}

TEST_CASE("ToVkImageCreateInfo - an array has the type of its elements", "[vulkan][imageconversion]") {
    CHECK(imageTypeOf(TextureDimensions::Texture1D) == VK_IMAGE_TYPE_1D);
    CHECK(imageTypeOf(TextureDimensions::Texture1DArray) == VK_IMAGE_TYPE_1D);
    CHECK(imageTypeOf(TextureDimensions::Texture2D) == VK_IMAGE_TYPE_2D);
    CHECK(imageTypeOf(TextureDimensions::Texture2DArray) == VK_IMAGE_TYPE_2D);
    CHECK(imageTypeOf(TextureDimensions::Texture3D) == VK_IMAGE_TYPE_3D);
    CHECK(imageTypeOf(TextureDimensions::CubeMap) == VK_IMAGE_TYPE_2D);
    CHECK(imageTypeOf(TextureDimensions::CubeMapArray) == VK_IMAGE_TYPE_2D);
}

TEST_CASE("HasValidLayers - only arrays have a free number of layers", "[vulkan][imageconversion]") {
    for (const TextureDimensions single : { TextureDimensions::Texture1D, TextureDimensions::Texture2D, TextureDimensions::Texture3D }) {
        CAPTURE(std::to_underlying(single));
        CHECK_FALSE(HasValidLayers(single, 0));
        CHECK(HasValidLayers(single, 1));
        CHECK_FALSE(HasValidLayers(single, 2));
    }

    for (const TextureDimensions array : { TextureDimensions::Texture1DArray, TextureDimensions::Texture2DArray }) {
        CAPTURE(std::to_underlying(array));
        CHECK_FALSE(HasValidLayers(array, 0));
        CHECK(HasValidLayers(array, 1));
        CHECK(HasValidLayers(array, 5));
    }

    CHECK_FALSE(HasValidLayers(TextureDimensions::CubeMap, 1));
    CHECK(HasValidLayers(TextureDimensions::CubeMap, 6));
    CHECK_FALSE(HasValidLayers(TextureDimensions::CubeMap, 12));

    CHECK_FALSE(HasValidLayers(TextureDimensions::CubeMapArray, 0));
    CHECK(HasValidLayers(TextureDimensions::CubeMapArray, 6));
    CHECK_FALSE(HasValidLayers(TextureDimensions::CubeMapArray, 8));
    CHECK(HasValidLayers(TextureDimensions::CubeMapArray, 12));
}

TEST_CASE("ToVkSampleCount - None and combined counts mean one sample", "[vulkan][imageconversion]") {
    CHECK(ToVkSampleCount(SampleCount::None) == VK_SAMPLE_COUNT_1_BIT);
    CHECK(ToVkSampleCount(static_cast<SampleCount>(std::to_underlying(SampleCount::X2) | std::to_underlying(SampleCount::X4))) == VK_SAMPLE_COUNT_1_BIT);

    CHECK(ToVkSampleCount(SampleCount::X1) == VK_SAMPLE_COUNT_1_BIT);
    CHECK(ToVkSampleCount(SampleCount::X2) == VK_SAMPLE_COUNT_2_BIT);
    CHECK(ToVkSampleCount(SampleCount::X4) == VK_SAMPLE_COUNT_4_BIT);
    CHECK(ToVkSampleCount(SampleCount::X8) == VK_SAMPLE_COUNT_8_BIT);
    CHECK(ToVkSampleCount(SampleCount::X16) == VK_SAMPLE_COUNT_16_BIT);
    CHECK(ToVkSampleCount(SampleCount::X32) == VK_SAMPLE_COUNT_32_BIT);
    CHECK(ToVkSampleCount(SampleCount::X64) == VK_SAMPLE_COUNT_64_BIT);
}

TEST_CASE("ToVkImageCreateInfo - each usage sets its own bit", "[vulkan][imageconversion]") {
    CHECK(usageOf(TextureUsage::None) == 0);
    CHECK(usageOf(TextureUsage::Sampled) == VK_IMAGE_USAGE_SAMPLED_BIT);
    CHECK(usageOf(TextureUsage::Storage) == VK_IMAGE_USAGE_STORAGE_BIT);
    CHECK(usageOf(TextureUsage::RenderTarget) == VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    CHECK(usageOf(TextureUsage::DepthStencil) == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    CHECK(usageOf(TextureUsage::CopySrc) == VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    CHECK(usageOf(TextureUsage::CopyDst) == VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    CHECK(usageOf(TextureUsage::TransientAttach) == VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT);

    CHECK(usageOf(TextureUsage::Sampled | TextureUsage::CopyDst) == VkImageUsageFlags{ VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT });
}

TEST_CASE("ToVkImageCreateInfo - takes every value from the descriptor", "[vulkan][imageconversion]") {
    const VkImageCreateInfo info = ToVkImageCreateInfo(TextureDescriptor{
        .Extents = Extent3D{ 64, 32, 1 },
        .Mips = 3,
        .Layers = 2,
        .Format = Format::RGBA8Unorm,
        .Dimension = TextureDimensions::Texture2DArray,
        .Samples = SampleCount::X4,
        .Usage = TextureUsage::RenderTarget,
    });

    CHECK(info.sType == VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    CHECK(info.flags == 0);
    CHECK(info.imageType == VK_IMAGE_TYPE_2D);
    CHECK(info.format == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(info.extent.width == 64);
    CHECK(info.extent.height == 32);
    CHECK(info.extent.depth == 1);
    CHECK(info.mipLevels == 3);
    CHECK(info.arrayLayers == 2);
    CHECK(info.samples == VK_SAMPLE_COUNT_4_BIT);
    CHECK(info.tiling == VK_IMAGE_TILING_OPTIMAL);
    CHECK(info.usage == VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    CHECK(info.initialLayout == VK_IMAGE_LAYOUT_UNDEFINED);
}

TEST_CASE("ToVkImageCreateInfo - cube maps and their arrays are 2D images that allow cube views", "[vulkan][imageconversion]") {
    for (const TextureDimensions dimension : { TextureDimensions::CubeMap, TextureDimensions::CubeMapArray }) {
        CAPTURE(std::to_underlying(dimension));

        const VkImageCreateInfo info = ToVkImageCreateInfo(TextureDescriptor{
            .Extents = Extent3D{ 64, 64, 1 },
            .Layers = 6,
            .Format = Format::RGBA16Float,
            .Dimension = dimension,
        });

        CHECK(info.imageType == VK_IMAGE_TYPE_2D);
        CHECK(info.flags == VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
        CHECK(info.arrayLayers == 6);
    }
}
