#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.core.temporary_directory;
import tests.renderer.shaders.shader_test_support;
import tests.support.mock_backend;
import vulkyrie.core.graphics_api;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;
using Vulkyrie::Tests::TemporaryDirectory;

namespace Vulkyrie::RendererTests {

    /** @brief `MockBackend`, but the renderer draws the triangle on it. */
    struct MockTriangleBackend final : MockBackend {
        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
    };

    /** @brief What the renderer passed to `RecordTriangle` last. */
    struct RecordedTriangle final {
        static inline const MockCommandList *sList{ nullptr };
        static inline bool sPresents{ false };
        static inline u32 sPipeline{ 0 };
        static inline u32 sColorImage{ 0 };
        static inline u32 sDepthImage{ 0 };
        static inline u32 sEndsWhileRecording{ 0 };
    };

    /** @brief Stands in for the Vulkan backend's function. The renderer finds it through the types of its arguments. */
    void RecordTriangle(bool presents, MockCommandList &list, const MockPipeline &pipeline, const MockImage &colorImage, const MockImage &depthImage) {
        RecordedTriangle::sList = &list;
        RecordedTriangle::sPresents = presents;
        RecordedTriangle::sPipeline = pipeline.Id;
        RecordedTriangle::sColorImage = colorImage.Id;
        RecordedTriangle::sDepthImage = depthImage.Id;
        RecordedTriangle::sEndsWhileRecording = list.Ends;
    }

} // namespace Vulkyrie::RendererTests

namespace {

    using Events = std::vector<std::string>;

    /** @brief Returns the settings for a renderer with a 640x480 window that `display` records.
     * @param display Must outlive the renderer. */
    [[nodiscard]] DeviceCreationInfo windowedInfo(MockDisplay &display) {
        // The mock only checks that there is a window.
        static int sWindow = 0;

        DeviceCreationInfo info{};
        info.WindowHandle = WindowHandle{ &sWindow, &display };
        info.FramebufferSize = Extent2D{ 640, 480 };

        return info;
    }

    /** @brief Returns the settings for a 640x480 renderer without a window that `display` records.
     * @param display Must outlive the renderer. */
    [[nodiscard]] DeviceCreationInfo headlessInfo(MockDisplay &display) {
        DeviceCreationInfo info{};
        info.WindowHandle = WindowHandle{ nullptr, &display };
        info.FramebufferSize = Extent2D{ 640, 480 };
        info.Headless = true;

        return info;
    }

    /** @brief Writes shader files with the triangle's names, and tells a renderer to load them.
     * @param info The renderer's settings.
     * @param directory Where the files go. The renderer reads them once, in `InitializeContext`.
     * @returns The settings with the shader folder. */
    [[nodiscard]] DeviceCreationInfo withTriangleShaders(DeviceCreationInfo info, const TemporaryDirectory &directory) {
        directory.Write("triangle.spv", CompiledShader({ { kVertex, "vertexMain" }, { kFragment, "fragmentMain" } }));
        info.Directories.Shaders = directory.Path();

        return info;
    }

    /** @brief Returns the events so far, and forgets them. */
    [[nodiscard]] Events eventsOf(MockDisplay &display) {
        return std::exchange(display.Events, {});
    }

} // namespace

TEST_CASE("RendererImpl - renders with any number of workers", "[renderer]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    RendererImpl<MockParallelBackend> renderer{ DeviceCreationInfo{ .WorkerCount = workerCount, .Headless = true } };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < MockParallelBackend::kFramesInFlight * 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    REQUIRE(renderer.GetStatistics().FrameIndex == MockParallelBackend::kFramesInFlight * 3);
}

TEMPLATE_TEST_CASE("RendererImpl - waits for the slot's last frame, acquires, submits, then presents", "[renderer]", MockBackend, MockThreeFrameBackend) {
    MockDisplay display;
    RendererImpl<TestType> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(eventsOf(display) == Events{ "CreateImage(1)" });

    for (u64 frame = 0; frame < 8; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        // Submits count from 1. A slot's first frame has nothing to wait for.
        const u64 submit = frame + 1;
        const u64 waitsFor = submit > TestType::kFramesInFlight ? submit - TestType::kFramesInFlight : 0;
        const u64 image = frame % 3 + 1;

        REQUIRE(eventsOf(display) == Events{ std::format("Wait({})", waitsFor),
                                             std::format("Acquire({})", image),
                                             std::format("Submit({})", submit),
                                             std::format("Present({})", image) });
    }
}

TEST_CASE("RendererImpl - ends the frame's list before submitting it", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < 4; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        REQUIRE(display.SubmittedLists == std::vector<usize>(frame + 1, 1));
        REQUIRE(display.Commands == std::vector<std::string>{ "Begin", "End" });
        display.Commands.clear();

        REQUIRE(RecordedTriangle::sList->Ends == RecordedTriangle::sEndsWhileRecording + 1);
        REQUIRE(RecordedTriangle::sList->Begins == RecordedTriangle::sList->Ends);
        REQUIRE(RecordedTriangle::sPresents);
        REQUIRE(RecordedTriangle::sColorImage == frame % 3 + 1);
        REQUIRE(RecordedTriangle::sDepthImage == 1);
    }
}

TEST_CASE("RendererImpl - a skipped frame changes nothing, and the next one is drawn as if it never happened", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    display.Events.clear();
    display.FailAcquire = true;

    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(renderer.GetStatistics().FrameIndex == 3);
    REQUIRE(eventsOf(display) == Events{ "Wait(2)", "Acquire(0)" });

    // More skipped frames than slots, so each slot would be affected. Only the swapchain and the depth image are replaced.
    for (u32 depthImage = 1; depthImage < 5; ++depthImage) {
        CAPTURE(depthImage);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.GetStatistics().FrameIndex == 3);
        REQUIRE(
            eventsOf(display) ==
            Events{ "Recreate(640)", std::format("DestroyImage({})", depthImage), std::format("CreateImage({})", depthImage + 1), "Wait(2)", "Acquire(0)" });
    }

    display.FailAcquire = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(renderer.GetStatistics().FrameIndex == 4);
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "DestroyImage(5)", "CreateImage(6)", "Wait(2)", "Acquire(1)", "Submit(4)", "Present(1)" });
}

TEST_CASE("RendererImpl - still draws and presents when the window only fits badly", "[renderer]") {
    MockDisplay display;
    display.SubOptimal = GENERATE(true, false);
    display.FailPresent = !display.SubOptimal;

    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();

    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(renderer.GetStatistics().FrameIndex == 1);
    REQUIRE(eventsOf(display) == Events{ "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });

    display.SubOptimal = false;
    display.FailPresent = false;

    // The next frame fixes the fit, and the one after that has nothing left to fix.
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "DestroyImage(1)", "CreateImage(2)", "Wait(0)", "Acquire(2)", "Submit(2)", "Present(2)" });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Wait(1)", "Acquire(3)", "Submit(3)", "Present(3)" });
}

TEST_CASE("RendererImpl - a resize or a VSync change does nothing until the next frame, which recreates once", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE_FALSE(display.VSync);
    display.Events.clear();

    SECTION("resized many times") {
        renderer.OnFrameBufferResized(Extent2D{ 100, 100 });
        renderer.OnFrameBufferResized(Extent2D{ 200, 200 });
        renderer.OnFrameBufferResized(Extent2D{ 300, 200 });
        REQUIRE(display.Events.empty());

        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(display.Events.front() == "Recreate(300)");
        REQUIRE_FALSE(display.VSync);
        REQUIRE(display.CreatedImages.back().Extents.Width == 300);
        REQUIRE(display.CreatedImages.back().Extents.Height == 200);
    }

    SECTION("VSync turned on") {
        renderer.SetVSync(true);
        REQUIRE(display.Events.empty());
        REQUIRE_FALSE(display.VSync);

        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(display.Events.front() == "Recreate(640)");
        REQUIRE(display.VSync);
    }

    SECTION("both") {
        renderer.SetVSync(true);
        renderer.OnFrameBufferResized(Extent2D{ 300, 200 });

        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(display.Events.front() == "Recreate(300)");
        REQUIRE(display.VSync);
    }

    REQUIRE(std::ranges::count_if(eventsOf(display), [](const std::string &event) { return event.starts_with("Recreate"); }) == 1);

    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Wait(1)", "Acquire(3)", "Submit(3)", "Present(3)" });
}

TEST_CASE("RendererImpl - the depth image has the size the window system chose, not the window's", "[renderer]") {
    MockDisplay display;
    display.ImposedSize = Extent2D{ 1280, 960 };

    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(display.CreatedImages.back().Extents.Width == 1280);
    REQUIRE(display.CreatedImages.back().Extents.Height == 960);

    display.ImposedSize = Extent2D{ 200, 150 };
    renderer.OnFrameBufferResized(Extent2D{ 100, 75 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedImages.back().Extents.Width == 200);
    REQUIRE(display.CreatedImages.back().Extents.Height == 150);
}

TEST_CASE("RendererImpl - skips every frame while the window is hidden", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    display.Events.clear();

    renderer.OnFrameBufferResized(Extent2D{ 0, 0 });

    for (u32 frame = 0; frame < 5; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.GetStatistics().FrameIndex == 1);
        REQUIRE(eventsOf(display) == Events{ "Recreate(0)" });
    }

    renderer.OnFrameBufferResized(Extent2D{ 640, 480 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "DestroyImage(1)", "CreateImage(2)", "Wait(0)", "Acquire(2)", "Submit(2)", "Present(2)" });
}

TEST_CASE("RendererImpl - can start with a hidden window", "[renderer]") {
    MockDisplay display;
    DeviceCreationInfo info = windowedInfo(display);
    info.FramebufferSize = Extent2D{ 0, 0 };

    RendererImpl<MockBackend> renderer{ info };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(display.Events.empty());

    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(eventsOf(display) == Events{ "Recreate(0)", "Recreate(0)" });

    renderer.OnFrameBufferResized(Extent2D{ 640, 480 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "CreateImage(1)", "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });
}

TEST_CASE("RendererImpl - tries again on the next frame after recreating fails", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });

    SECTION("the swapchain") {
        display.FailRecreate = true;
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "Recreate(300)" });

        display.FailRecreate = false;
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "DestroyImage(1)", "CreateImage(2)", "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });
    }

    SECTION("the depth image") {
        display.FailCreateImage = true;
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "DestroyImage(1)", "Recreate(300)" });

        display.FailCreateImage = false;
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "CreateImage(2)", "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });
    }

    REQUIRE_FALSE(renderer.DeviceLost());
}

TEST_CASE("RendererImpl - reports a device lost while recreating", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();

    display.LoseDeviceAt = "Recreate";
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });
    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(eventsOf(display) == Events{ "Recreate(300)" });

    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(display.Events.empty());
}

TEST_CASE("RendererImpl - reports a lost device in the frame that loses it", "[renderer]") {
    const auto [loseAt, expected] = GENERATE(table<std::string, Events>({
        { "Wait", { "Wait(0)", "Acquire(1)" } },
        { "Acquire", { "Wait(0)", "Acquire(1)" } },
        { "Submit", { "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" } },
        { "Present", { "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" } },
    }));
    CAPTURE(loseAt);

    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();
    display.LoseDeviceAt = loseAt;

    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(renderer.DeviceLost());
    REQUIRE(eventsOf(display) == expected);

    // From then on, nothing reaches the GPU.
    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(display.Events.empty());
}

TEST_CASE("RendererImpl - submits without a window, but acquires and presents nothing", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ headlessInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();

    // Neither has a swapchain to change.
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });
    renderer.SetVSync(true);

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    REQUIRE(eventsOf(display) == Events{ "Wait(0)", "Submit(1)", "Wait(0)", "Submit(2)", "Wait(1)", "Submit(3)" });
}

TEST_CASE("RendererImpl - without a window, draws every frame into its own image", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;

    {
        RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(headlessInfo(display), shaders) };
        REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
        REQUIRE(eventsOf(display) == Events{ "CreateImage(1)", "CreateImage(2)" });

        for (u32 frame = 0; frame < 4; ++frame) {
            CAPTURE(frame);
            REQUIRE(renderer.Render() == FrameResult::Rendered);

            REQUIRE(display.SubmittedLists == std::vector<usize>(frame + 1, 1));
            REQUIRE_FALSE(RecordedTriangle::sPresents);
            REQUIRE(RecordedTriangle::sDepthImage == 1);
            REQUIRE(RecordedTriangle::sColorImage == 2);
        }

        display.Events.clear();
    }

    std::ranges::sort(display.Events);
    REQUIRE(display.Events == Events{ "DestroyImage(1)", "DestroyImage(2)" });
}

TEST_CASE("RendererImpl - without a window, creates images of the configured size that can be drawn into and copied", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ headlessInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const Extent3D size{ 640, 480, 1 };
    const TextureDescriptor depth{ .Extents = size, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };
    const TextureDescriptor color{ .Extents = size, .Format = Format::BGRA8Unorm, .Usage = TextureUsage::RenderTarget | TextureUsage::CopySrc };

    REQUIRE(display.CreatedImages == std::vector{ depth, color });
}

TEST_CASE("RendererImpl - without a window, reports a device lost by a submit", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ headlessInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();
    display.LoseDeviceAt = "Submit";

    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(eventsOf(display) == Events{ "Wait(0)", "Submit(1)" });

    REQUIRE(renderer.Render() == FrameResult::DeviceLost);
    REQUIRE(display.Events.empty());
}

TEST_CASE("RendererImpl - keeps exactly one depth image through any number of resizes", "[renderer]") {
    MockDisplay display;

    {
        RendererImpl<MockBackend> renderer{ windowedInfo(display) };
        REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        for (u32 size = 100; size < 105; ++size) {
            renderer.OnFrameBufferResized(Extent2D{ size, size });
            REQUIRE(renderer.Render() == FrameResult::Rendered);
        }
    }

    const auto idsOf = [&display](std::string_view event) {
        std::vector<std::string> ids;

        for (const std::string &e : display.Events) {
            if (e.starts_with(event)) ids.push_back(e.substr(event.size()));
        }

        return ids;
    };

    // Each one is destroyed exactly once, the last with the renderer.
    REQUIRE(idsOf("CreateImage") == std::vector<std::string>{ "(1)", "(2)", "(3)", "(4)", "(5)", "(6)" });
    REQUIRE(idsOf("DestroyImage") == idsOf("CreateImage"));
}

TEST_CASE("RendererImpl - doesn't start without a depth image", "[renderer]") {
    MockDisplay display;
    display.FailCreateImage = true;

    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::FailedToCreateVulkanImage);
    REQUIRE(display.Events.empty());
}

TEST_CASE("RendererImpl - without a window, doesn't start if either image can't be created", "[renderer]") {
    MockDisplay display;

    SECTION("the first") {
        display.MaxImages = 0;
        RendererImpl<MockBackend> renderer{ headlessInfo(display) };
        REQUIRE(renderer.InitializeContext() == StatusCode::FailedToCreateVulkanImage);
        REQUIRE(display.Events.empty());
    }

    SECTION("the second, which leaves the first to be destroyed with the renderer") {
        display.MaxImages = 1;

        {
            RendererImpl<MockBackend> renderer{ headlessInfo(display) };
            REQUIRE(renderer.InitializeContext() == StatusCode::FailedToCreateVulkanImage);
            REQUIRE(eventsOf(display) == Events{ "CreateImage(1)" });
        }

        REQUIRE(display.Events == Events{ "DestroyImage(1)" });
    }
}

TEST_CASE("RendererImpl - builds the triangle's pipeline once, for the images it draws into", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.SwapchainFormat = Format::RGBA8Unorm;

    const bool headless = GENERATE(true, false);
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(headless ? headlessInfo(display) : windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 width = 100; width < 104; ++width) {
        renderer.OnFrameBufferResized(Extent2D{ width, 200 });
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(RecordedTriangle::sPipeline != 0);
    }

    REQUIRE(display.CreatedPipelines.size() == 1);

    const GraphicsPipelineDescriptor &pipeline = display.CreatedPipelines.front();
    REQUIRE(pipeline.RenderTargetLayout.ColorCount == 1);
    REQUIRE(pipeline.RenderTargetLayout.ColorFormats[0] == (headless ? Format::BGRA8Unorm : Format::RGBA8Unorm));
    REQUIRE(pipeline.RenderTargetLayout.DepthFormat == Format::D32Float);
    REQUIRE(pipeline.DepthStencil.DepthTest);
    REQUIRE(pipeline.DepthStencil.DepthWrite);
}

TEST_CASE("RendererImpl - doesn't start without the triangle's shaders", "[renderer]") {
    const TemporaryDirectory directory;
    MockDisplay display;
    DeviceCreationInfo info = GENERATE(true, false) ? headlessInfo(display) : windowedInfo(display);

    SECTION("no shader folder is given") {
        RendererImpl<MockTriangleBackend> renderer{ info };
        REQUIRE(renderer.InitializeContext() == StatusCode::ShaderNotFound);
    }

    SECTION("the folder doesn't exist") {
        info.Directories.Shaders = directory.Path() / "missing";
        RendererImpl<MockTriangleBackend> renderer{ info };
        REQUIRE(renderer.InitializeContext() == StatusCode::FailedToLoadSpirvShaders);
        REQUIRE(display.Events.empty());
    }

    SECTION("the folder has only other shaders") {
        directory.Write("other.spv", CompiledShader({ { kVertex, "vertexMain" }, { kFragment, "fragmentMain" } }));
        info.Directories.Shaders = directory.Path();
        RendererImpl<MockTriangleBackend> renderer{ info };
        REQUIRE(renderer.InitializeContext() == StatusCode::ShaderNotFound);
    }

    SECTION("one of the two is missing") {
        directory.Write("triangle.spv", CompiledShader({ { kVertex, "vertexMain" } }));
        info.Directories.Shaders = directory.Path();
        RendererImpl<MockTriangleBackend> renderer{ info };
        REQUIRE(renderer.InitializeContext() == StatusCode::ShaderNotFound);
    }

    REQUIRE(display.CreatedPipelines.empty());
}

TEST_CASE("RendererImpl - doesn't start if the triangle's pipeline can't be built", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.FailCreatePipeline = true;

    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(GENERATE(true, false) ? headlessInfo(display) : windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::FailedToCreateVulkanGraphicsPipeline);
}

TEST_CASE("RendererImpl - never draws with a pipeline for another format, and tries again until it has the right one", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(renderer.Render() == FrameResult::Rendered);

    const u32 firstPipeline = RecordedTriangle::sPipeline;
    REQUIRE(display.CreatedPipelines.size() == 1);

    // As when the window moves to a display with other formats.
    display.SwapchainFormat = Format::RGBA8Unorm;
    display.FailCreatePipeline = true;
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });

    for (u32 frame = 0; frame < 3; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(display.SubmittedLists.size() == 1);
    }

    display.FailCreatePipeline = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.SubmittedLists.size() == 2);
    REQUIRE(display.CreatedPipelines.size() == 2);
    REQUIRE(display.CreatedPipelines.back().RenderTargetLayout.ColorFormats[0] == Format::RGBA8Unorm);
    REQUIRE(RecordedTriangle::sPipeline != firstPipeline);
}

TEST_CASE("RendererImpl - a window that starts hidden gets its pipeline when it is shown", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    DeviceCreationInfo info = withTriangleShaders(windowedInfo(display), shaders);
    info.FramebufferSize = Extent2D{ 0, 0 };

    RendererImpl<MockTriangleBackend> renderer{ info };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(display.CreatedPipelines.empty());

    renderer.OnFrameBufferResized(Extent2D{ 640, 480 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedPipelines.size() == 1);
    REQUIRE(display.CreatedPipelines.front().RenderTargetLayout.ColorFormats[0] == Format::BGRA8Unorm);
    REQUIRE(RecordedTriangle::sPipeline != 0);
}
