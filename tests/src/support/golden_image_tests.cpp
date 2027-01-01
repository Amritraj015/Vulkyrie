#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.core.temporary_directory;
import tests.support.golden_image;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.captured_image;

using namespace Vulkyrie;
using namespace Vulkyrie::Tests;

namespace {

    /** @brief An image that isn't square and whose pixels are all different. This shows if rows or channels are mixed
     * up. */
    [[nodiscard]] CapturedImage testImage() {
        CapturedImage image{ .Extents = Extent2D{ 7, 5 }, .Pixels = {} };

        for (u32 i = 0; i < 35; ++i) {
            image.Pixels.push_back(Rgba8{ static_cast<u8>(i * 5 + 10), static_cast<u8>(i * 3 + 20), static_cast<u8>(i + 30), static_cast<u8>(255 - i) });
        }

        return image;
    }

} // namespace

TEST_CASE("CompareImages - equal pictures have no differences", "[goldenimage]") {
    const ImageDifference difference = CompareImages(testImage(), testImage());

    REQUIRE(difference.Pixels == 0);
    REQUIRE(difference.Picture.Extents == testImage().Extents);
    REQUIRE(difference.Picture.Pixels == std::vector<Rgba8>(35, Rgba8{ 0, 0, 0, 255 }));
}

TEST_CASE("CompareImages - a pixel differs if any channel is more than 4 away", "[goldenimage]") {
    u8 Rgba8::*const channel = GENERATE(&Rgba8::R, &Rgba8::G, &Rgba8::B, &Rgba8::A);
    const i32 sign = GENERATE(-1, 1);

    const auto differencesWhenMovedBy = [&](i32 amount) {
        CapturedImage image = testImage();
        image.Pixels[9].*channel = static_cast<u8>(image.Pixels[9].*channel + sign * amount);

        return CompareImages(image, testImage());
    };

    REQUIRE(differencesWhenMovedBy(4).Pixels == 0);

    const ImageDifference difference = differencesWhenMovedBy(5);
    REQUIRE(difference.Pixels == 1);
    REQUIRE(difference.Picture.At(2, 1) == Rgba8{ 255, 255, 255, 255 });
    REQUIRE(std::ranges::count(difference.Picture.Pixels, Rgba8{ 0, 0, 0, 255 }) == 34);
}

TEST_CASE("CompareImages - counts pixels, not channels", "[goldenimage]") {
    CapturedImage image = testImage();
    image.Pixels.front() = Rgba8{ 200, 200, 200, 0 };
    image.Pixels.back() = Rgba8{ 0, 0, 0, 0 };

    REQUIRE(CompareImages(image, testImage()).Pixels == 2);
}

TEST_CASE("AllowedDifferences - is stricter for the driver that draws golden images", "[goldenimage]") {
    REQUIRE(AllowedDifferences(10'000, DeviceType::CPU) == 50);
    REQUIRE(AllowedDifferences(10'000, DeviceType::DiscreteGPU) == 200);
    REQUIRE(AllowedDifferences(10'000, DeviceType::IntegratedGPU) == 200);
    REQUIRE(AllowedDifferences(35, DeviceType::CPU) == 0);
}

TEST_CASE("SavePng and LoadPng - a picture survives the round trip", "[goldenimage]") {
    const TemporaryDirectory directory;
    const std::filesystem::path file = directory.Path() / "new folder" / "image.png";

    SavePng(file, testImage());
    const std::optional<CapturedImage> loaded = LoadPng(file);

    REQUIRE(loaded.has_value());
    REQUIRE(loaded->Extents == testImage().Extents);
    REQUIRE(loaded->Pixels == testImage().Pixels);
}

TEST_CASE("LoadPng - returns nothing for a missing or damaged file", "[goldenimage]") {
    const TemporaryDirectory directory;
    directory.Write("damaged.png", std::as_bytes(std::span{ "not a picture" }));

    REQUIRE_FALSE(LoadPng(directory.Path() / "missing.png").has_value());
    REQUIRE_FALSE(LoadPng(directory.Path() / "damaged.png").has_value());
}
