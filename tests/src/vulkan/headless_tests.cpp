module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.support.golden_image;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.captured_image;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::RequireGoldenImage;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    /** @brief Every message from the validation layer, from the end of the renderer's startup until its instance is destroyed. */
    struct Messages final {
        static inline std::vector<std::string> sTexts{};
        static inline VkDebugUtilsMessengerEXT sMessenger{ VK_NULL_HANDLE };
        static inline PFN_vkDestroyInstance sDestroyInstance{ nullptr };
    };

    VKAPI_ATTR VkBool32 VKAPI_CALL collectMessage(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                                  VkDebugUtilsMessageTypeFlagsEXT,
                                                  const VkDebugUtilsMessengerCallbackDataEXT *data,
                                                  void *) {
        Messages::sTexts.emplace_back(data->pMessage);

        return VK_FALSE;
    }

    /** @brief Stops collecting at the last possible moment, so that messages about objects that were never destroyed count too. */
    VKAPI_ATTR void VKAPI_CALL destroyMessengerThenInstance(VkInstance instance, const VkAllocationCallbacks *allocator) {
        vkDestroyDebugUtilsMessengerEXT(instance, Messages::sMessenger, nullptr);
        Messages::sDestroyInstance(instance, allocator);
    }

    /** @brief A renderer without a window. Skips the test on a machine that can't have one.
     *
     * When it's destroyed, it checks that the validation layer had nothing to say and that all GPU memory was given back. */
    class HeadlessRenderer final {
    public:
        explicit HeadlessRenderer(Extent2D size) {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.FramebufferSize = size;
            info.Headless = true;
            info.ValidationSettings.Enabled = true;
            info.Directories.Shaders = std::filesystem::path{ VULKYRIE_TESTS_DIRECTORY } / "assets" / "shaders";
            mRenderer = CreateVulkanRenderer(info);

            const StatusCode status = mRenderer->InitializeContext();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);

            Messages::sTexts.clear();
            Messages::sDestroyInstance = vkDestroyInstance;

            VkDebugUtilsMessengerCreateInfoEXT messengerInfo{};
            messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            messengerInfo.messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            messengerInfo.pfnUserCallback = &collectMessage;
            REQUIRE(VK_SUCCESS == vkCreateDebugUtilsMessengerEXT(volkGetLoadedInstance(), &messengerInfo, nullptr, &Messages::sMessenger));
        }

        VE_DELETE_MOVE_AND_COPY(HeadlessRenderer);

        ~HeadlessRenderer() {
            {
                const FunctionOverride destroyInstance(vkDestroyInstance, &destroyMessengerThenInstance);
                mRenderer.reset();
            }

            CHECK(Messages::sTexts == std::vector<std::string>{});
            CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == mGpuBytesBefore);
        }

        [[nodiscard]] Renderer &Get() {
            return *mRenderer;
        }

        /** @brief Copies the last frame to the CPU. */
        [[nodiscard]] std::expected<CapturedImage, StatusCode> Capture() {
            return static_cast<RendererImpl<VulkanBackend> &>(*mRenderer).ReadbackColorImage();
        }

    private:
        i64 mGpuBytesBefore{ MemoryTracker::CurrentBytes(MemoryTag::GpuVram) };
        Scope<Renderer> mRenderer;
    };

    /** @brief Works out what `triangle.slang` draws at one pixel, without the GPU.
     *
     * In the shader's coordinates, -1 to 1 with y pointing up, the corners are red at (0, 0.5), blue at (-0.5, -0.5) and green at
     * (0.5, -0.5).
     * @returns The colour, or nothing if the pixel's centre is on an edge, where a GPU may decide either way. */
    [[nodiscard]] std::optional<Rgba8> expectedPixel(u32 x, u32 y, Extent2D size) {
        const f64 px = (x + 0.5) / size.Width * 2.0 - 1.0;
        // Rows are counted from the top, so this one points down.
        const f64 py = (y + 0.5) / size.Height * 2.0 - 1.0;

        // The share of each corner's colour. They add up to 1, and one is negative outside the triangle.
        const f64 red = 0.5 - py;
        const f64 green = (1.0 - red) / 2.0 + px;
        const f64 blue = (1.0 - red) / 2.0 - px;
        const f64 lowest = std::min({ red, green, blue });

        if (std::abs(lowest) < 0.001) return std::nullopt;

        // The background is 0.01 in every channel.
        if (lowest < 0.0) return Rgba8{ 3, 3, 3, 255 };

        const auto toByte = [](f64 share) { return static_cast<u8>(std::lround(share * 255.0)); };

        return Rgba8{ toByte(red), toByte(green), toByte(blue), 255 };
    }

    /** @brief Checks every pixel of the triangle. */
    void requireTriangle(const CapturedImage &image, Extent2D size) {
        REQUIRE(image.Extents == size);
        REQUIRE(image.Pixels.size() == usize{ size.Width } * size.Height);

        // Rounding may differ by 1 between GPUs.
        const auto close = [](u8 a, u8 b) { return std::abs(a - b) <= 1; };

        usize wrong = 0;
        std::string firstWrong;

        for (u32 y = 0; y < size.Height; ++y) {
            for (u32 x = 0; x < size.Width; ++x) {
                const std::optional<Rgba8> expected = expectedPixel(x, y, size);
                if (!expected.has_value()) continue;

                const Rgba8 actual = image.At(x, y);
                if (close(actual.R, expected->R) && close(actual.G, expected->G) && close(actual.B, expected->B) && actual.A == expected->A) continue;

                if (0 == wrong++) {
                    firstWrong = std::format("({}, {}) is ({}, {}, {}, {}), not ({}, {}, {}, {})",
                                             x,
                                             y,
                                             actual.R,
                                             actual.G,
                                             actual.B,
                                             actual.A,
                                             expected->R,
                                             expected->G,
                                             expected->B,
                                             expected->A);
                }
            }
        }

        CAPTURE(firstWrong);
        REQUIRE(wrong == 0);
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateCommandPool(VkDevice, const VkCommandPoolCreateInfo *, const VkAllocationCallbacks *, VkCommandPool *) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo *, VkCommandBuffer *) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingSubmit(VkQueue, u32, const VkSubmitInfo2 *, VkFence) {
        return VK_ERROR_DEVICE_LOST;
    }

} // namespace

TEST_CASE("Headless renderer - draws the triangle, and every pixel can be read back", "[gpu][vulkan][headless]") {
    // Neither square nor a multiple of anything, so that mixed-up rows, columns or row lengths show.
    const Extent2D size = GENERATE(Extent2D{ 64, 48 }, Extent2D{ 37, 53 }, Extent2D{ 1, 1 }, Extent2D{ 1920, 1080 });
    CAPTURE(size.Width, size.Height);
    HeadlessRenderer renderer(size);

    // Once per frame in flight, then with several frames between two copies.
    for (const u32 frames : { 1U, 1U, 5U }) {
        for (u32 frame = 0; frame < frames; ++frame) {
            REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
        }

        const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
        REQUIRE(image.has_value());
        requireTriangle(*image, size);
    }

    REQUIRE(renderer.Get().GetStatistics().FrameIndex == 7);
    REQUIRE_FALSE(renderer.Get().DeviceLost());
}

TEST_CASE("Headless renderer - the triangle matches its golden image", "[gpu][vulkan][headless]") {
    HeadlessRenderer renderer(Extent2D{ 256, 192 });
    REQUIRE(renderer.Get().Render() == FrameResult::Rendered);

    const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
    REQUIRE(image.has_value());
    RequireGoldenImage("triangle", *image, renderer.Get().QueryCapabilities().Identity.DeviceType);
}

TEST_CASE("Headless renderer - reading a frame twice gives the same picture", "[gpu][vulkan][headless]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 });
    REQUIRE(renderer.Get().Render() == FrameResult::Rendered);

    const std::expected<CapturedImage, StatusCode> first = renderer.Capture();
    const std::expected<CapturedImage, StatusCode> second = renderer.Capture();
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(first->Pixels == second->Pixels);
}

TEST_CASE("Headless renderer - keeps its size, whatever a window would do", "[gpu][vulkan][headless]") {
    const Extent2D size{ 64, 48 };
    HeadlessRenderer renderer(size);

    renderer.Get().OnFrameBufferResized(GENERATE(Extent2D{ 0, 0 }, Extent2D{ 200, 100 }));
    renderer.Get().SetVSync(true);
    REQUIRE(renderer.Get().Render() == FrameResult::Rendered);

    const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
    REQUIRE(image.has_value());
    requireTriangle(*image, size);
}

TEST_CASE("Headless renderer - starts and stops without drawing", "[gpu][vulkan][headless]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 });

    REQUIRE(renderer.Get().ContextCreated());
    REQUIRE(renderer.Get().GetStatistics().FrameIndex == 0);
}

TEST_CASE("Headless renderer - loads nothing for windows", "[gpu][vulkan][headless]") {
    // Until GLFW has started it names no extensions, so there would be nothing to leave out. Fails without a display, which is fine.
    (void)glfwInit();

    HeadlessRenderer renderer(Extent2D{ 64, 48 });

    // The driver only hands out functions of extensions that are on.
    REQUIRE(nullptr == vkDestroySurfaceKHR);
    REQUIRE(nullptr == vkGetPhysicalDeviceSurfaceCapabilities2KHR);
    REQUIRE(nullptr == vkCreateSwapchainKHR);
    REQUIRE(nullptr == vkQueuePresentKHR);
}

TEST_CASE("Headless renderer - reports why a frame can't be read back, and leaks nothing", "[gpu][vulkan][headless]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 });
    REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
    renderer.Get().WaitIdle();

    SECTION("no command pool, which the next try can survive") {
        {
            const FunctionOverride create(vkCreateCommandPool, &failingCreateCommandPool);
            const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
            REQUIRE_FALSE(image.has_value());
            REQUIRE(image.error() == StatusCode::FailedToCreateCommandPool);
        }

        REQUIRE_FALSE(renderer.Get().DeviceLost());
        REQUIRE(renderer.Capture().has_value());
    }

    SECTION("no command list") {
        const FunctionOverride allocate(vkAllocateCommandBuffers, &failingAllocateCommandBuffers);
        const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
        REQUIRE_FALSE(image.has_value());
        REQUIRE(image.error() == StatusCode::FailedToAllocateCommandBuffer);
    }

    SECTION("a failed submit") {
        const FunctionOverride submit(vkQueueSubmit2, &failingSubmit);
        const std::expected<CapturedImage, StatusCode> image = renderer.Capture();
        REQUIRE_FALSE(image.has_value());
        REQUIRE(image.error() == StatusCode::FailedToReadbackVulkanImage);
        REQUIRE(renderer.Get().DeviceLost());
    }
}

TEST_CASE("VulkanContext::ReadbackImage - refuses a null image", "[gpu][vulkan][headless]") {
    DeviceCreationInfo info = MakeTestDeviceInfo();
    info.Headless = true;
    info.ValidationSettings.Enabled = true;

    VulkanContext context(info);
    const StatusCode status = context.Initialize();
    SkipWithoutGpu(status);
    REQUIRE(StatusCode::Successful == status);

    // What a renderer with a window passes.
    const std::expected<CapturedImage, StatusCode> image = context.ReadbackImage(VulkanImage{});
    REQUIRE_FALSE(image.has_value());
    REQUIRE(image.error() == StatusCode::FailedToReadbackVulkanImage);
    REQUIRE(context.ValidationErrorCount() == 0);
    REQUIRE_FALSE(context.DeviceLost());
}

TEST_CASE("VulkanContext - fails to start with neither a window nor Headless", "[gpu][vulkan][headless]") {
    if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
    if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

    VulkanContext context(DeviceCreationInfo{});
    const StatusCode status = context.Initialize();
    SkipWithoutGpu(status);

    REQUIRE(status == StatusCode::CannotCreateSurfaceWithoutWindowHandle);
    REQUIRE_FALSE(context.ContextCreated());
    REQUIRE(VK_NULL_HANDLE == context.Device());
}
