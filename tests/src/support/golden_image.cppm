export module tests.support.golden_image;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.captured_image;

export namespace Vulkyrie::Tests {

    /** @brief How two pictures of the same size differ. */
    struct ImageDifference final {
        /** @brief How many pixels differ by more than 4 out of 255 in any channel. */
        usize Pixels{ 0 };

        /** @brief White where they differ, black everywhere else. */
        CapturedImage Picture;
    };

    /** @brief Compares two pictures of the same size, pixel by pixel. */
    [[nodiscard]] ImageDifference CompareImages(const CapturedImage &actual, const CapturedImage &expected);

    /** @brief Returns how many pixels of a picture may differ from its golden image: 0.5% from the software driver, which drew it, and 2%
     * from a GPU.
     * @param pixels How many pixels the picture has.
     * @param device What drew the picture. */
    [[nodiscard]] usize AllowedDifferences(usize pixels, DeviceType device);

    /** @brief Saves a picture as a PNG, and creates its folder. Fails the test if it can't. */
    void SavePng(const std::filesystem::path &file, const CapturedImage &image);

    /** @brief Loads a PNG.
     * @returns The picture, or nothing if the file is missing or isn't a PNG. */
    [[nodiscard]] std::optional<CapturedImage> LoadPng(const std::filesystem::path &file);

    /** @brief Fails the test unless a picture matches `tests/src/assets/golden/<name>.png`. A failure saves the picture and where it differs
     * in `golden_failures/`, beside the tests.
     *
     * With the environment variable `VULKYRIE_UPDATE_GOLDEN=1` it saves the picture as the new golden image instead, which only the
     * software driver may do. Look at it before committing it.
     * @param name The golden image's file name, without `.png`.
     * @param image The picture to check. At most 256x256.
     * @param device What drew it. */
    void RequireGoldenImage(std::string_view name, const CapturedImage &image, DeviceType device);

} // namespace Vulkyrie::Tests
