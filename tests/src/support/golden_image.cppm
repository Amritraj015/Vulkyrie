export module tests.support.golden_image;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.captured_image;

export namespace Vulkyrie::Tests {

    /** @brief How two images of the same size differ. */
    struct ImageDifference final {
        /** @brief How many pixels differ by more than 4 of 255 in any channel. */
        usize Pixels{ 0 };

        /** @brief An image that is white where the two differ, and black everywhere else. */
        CapturedImage Picture;
    };

    /** @brief Compares two images of the same size, pixel by pixel. */
    [[nodiscard]] ImageDifference CompareImages(const CapturedImage &actual, const CapturedImage &expected);

    /** @brief Returns how many pixels of an image may differ from its golden image. This is 0.5% for the software
     * driver, which created the golden images, and 2% for a GPU.
     * @param pixels How many pixels the image has.
     * @param device The device that rendered the image. */
    [[nodiscard]] usize AllowedDifferences(usize pixels, DeviceType device);

    /** @brief Saves an image as a PNG file, and creates its folder. The test fails if this isn't possible. */
    void SavePng(const std::filesystem::path &file, const CapturedImage &image);

    /** @brief Loads a PNG file.
     * @returns The image, or nothing if the file doesn't exist or isn't a PNG. */
    [[nodiscard]] std::optional<CapturedImage> LoadPng(const std::filesystem::path &file);

    /** @brief Fails the test if an image doesn't match `tests/src/assets/golden/<name>.png`. In that case, the image
     * and its differences are saved in `golden_failures/`, next to the tests.
     *
     * With `--update-golden`, the image is saved as the new golden image instead. Only the software driver may do that.
     * Look at the new image before you commit it.
     * @param name The file name of the golden image, without `.png`.
     * @param image The image to check. It may have at most 256x256 pixels.
     * @param device The device that rendered the image. */
    void RequireGoldenImage(std::string_view name, const CapturedImage &image, DeviceType device);

} // namespace Vulkyrie::Tests
