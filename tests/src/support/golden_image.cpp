module;

#include <cstdlib>

#include <stb_image.h>
#include <stb_image_write.h>
#include <catch2/catch_test_macros.hpp>

module tests.support.golden_image;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.captured_image;

namespace Vulkyrie::Tests {

    namespace {

        constexpr i32 kLargestDifference = 4;
        constexpr u32 kLargestSide = 256;

        // PNG files are read and written straight from the pixels.
        static_assert(sizeof(Rgba8) == 4);

        [[nodiscard]] bool close(u8 a, u8 b) {
            return std::abs(i32{ a } - i32{ b }) <= kLargestDifference;
        }

    } // namespace

    ImageDifference CompareImages(const CapturedImage &actual, const CapturedImage &expected) {
        REQUIRE(actual.Extents == expected.Extents);
        REQUIRE(actual.Pixels.size() == expected.Pixels.size());

        ImageDifference difference{ .Pixels = 0, .Picture = { .Extents = actual.Extents, .Pixels = {} } };
        difference.Picture.Pixels.reserve(actual.Pixels.size());

        for (const auto &[a, b] : std::views::zip(actual.Pixels, expected.Pixels)) {
            const bool same = close(a.R, b.R) && close(a.G, b.G) && close(a.B, b.B) && close(a.A, b.A);

            difference.Picture.Pixels.push_back(same ? Rgba8{ 0, 0, 0, 255 } : Rgba8{ 255, 255, 255, 255 });
            difference.Pixels += same ? 0 : 1;
        }

        return difference;
    }

    usize AllowedDifferences(usize pixels, DeviceType device) {
        return pixels * (DeviceType::CPU == device ? 5 : 20) / 1000;
    }

    void SavePng(const std::filesystem::path &file, const CapturedImage &image) {
        std::filesystem::create_directories(file.parent_path());

        const i32 width = static_cast<i32>(image.Extents.Width);
        const i32 height = static_cast<i32>(image.Extents.Height);

        INFO("Saving " << file.string());
        REQUIRE(0 != stbi_write_png(file.string().c_str(), width, height, 4, image.Pixels.data(), width * 4));
    }

    std::optional<CapturedImage> LoadPng(const std::filesystem::path &file) {
        i32 width = 0;
        i32 height = 0;
        i32 channels = 0;
        const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> bytes(stbi_load(file.string().c_str(), &width, &height, &channels, 4), &stbi_image_free);

        if (nullptr == bytes) {
            return std::nullopt;
        }

        CapturedImage image{ .Extents = Extent2D{ static_cast<u32>(width), static_cast<u32>(height) }, .Pixels = {} };
        image.Pixels.resize(usize{ image.Extents.Width } * image.Extents.Height);
        std::memcpy(image.Pixels.data(), bytes.get(), image.Pixels.size() * sizeof(Rgba8));

        return image;
    }

    void RequireGoldenImage(std::string_view name, const CapturedImage &image, DeviceType device) {
        REQUIRE(image.Extents.Width <= kLargestSide);
        REQUIRE(image.Extents.Height <= kLargestSide);

        const std::filesystem::path golden = std::filesystem::path{ VULKYRIE_GOLDEN_DIRECTORY } / std::format("{}.png", name);

        if (const char *update = std::getenv("VULKYRIE_UPDATE_GOLDEN"); nullptr != update && std::string_view{ update } == "1") {
            INFO("Golden images must come from the software driver.");
            REQUIRE(DeviceType::CPU == device);

            SavePng(golden, image);
            WARN("Saved a new golden image. Look at it before committing: " << golden.string());
            return;
        }

        INFO("Golden image: " << golden.string());
        const std::optional<CapturedImage> expected = LoadPng(golden);
        REQUIRE(expected.has_value());

        const ImageDifference difference = CompareImages(image, *expected);
        const usize allowed = AllowedDifferences(image.Pixels.size(), device);

        if (difference.Pixels > allowed) {
            const std::filesystem::path failures{ VULKYRIE_GOLDEN_FAILURES_DIRECTORY };
            const std::filesystem::path actualFile = failures / std::format("{}.png", name);
            const std::filesystem::path differenceFile = failures / std::format("{}.difference.png", name);

            SavePng(actualFile, image);
            SavePng(differenceFile, difference.Picture);

            FAIL(difference.Pixels << " pixels differ, and at most " << allowed << " may. The picture: " << actualFile.string()
                                   << ". Where it differs: " << differenceFile.string());
        }
    }

} // namespace Vulkyrie::Tests
