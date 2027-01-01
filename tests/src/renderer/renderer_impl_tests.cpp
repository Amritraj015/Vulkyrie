#include "vulkyrie_macros.hpp"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.core.temporary_directory;
import tests.renderer.frame_graph.frame_graph_test_support;
import tests.renderer.shaders.shader_test_support;
import tests.support.mock_backend;
import tests.support.profiler_session;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.graphics_api;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.renderer.renderer_statistics;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;
using Vulkyrie::FrameGraphTests::Discard;
using Vulkyrie::FrameGraphTests::Transition;
using Vulkyrie::Tests::TemporaryDirectory;

namespace Vulkyrie::RendererTests {

    /** @brief `MockBackend`, but the renderer draws the triangle on it. */
    struct MockTriangleBackend final : MockBackend {
        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
    };

    /** @brief The same, but its command list writes nothing down. */
    struct MockSilentTriangleBackend final : MockBackend {
        using CommandList = MockSilentCommandList;
        using CommandPool = MockCommandPool<MockSilentCommandList>;

        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
    };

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

    /** @brief Returns the commands submitted so far, and forgets them. */
    [[nodiscard]] Events commandsOf(MockDisplay &display) {
        return std::exchange(display.Commands, {});
    }

    /** @brief What a frame with the triangle draws with. */
    struct TriangleFrame final {
        /** @brief The ids of the images. */
        u32 Color{ 0 };
        u32 Depth{ 0 };

        /** @brief Whether the depth texture was created in this frame, so that nothing used it before. */
        bool NewDepth{ false };

        /** @brief Whether the color image is the window's. */
        bool Presents{ true };

        /** @brief Whether the frame is measured. */
        bool IsMeasured{ false };
    };

    /** @brief Returns every command that a 640x480 frame with the triangle submits. Its pipeline is the third object that isn't an image,
     * after the two shader modules. */
    [[nodiscard]] Events triangleCommands(const TriangleFrame &frame) {
        const PipelineStage depthTests = PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests;

        Events commands{
            "Begin",
            "WriteTimestamp(0)",
            "BeginLabel(Triangle)",
            "Batch(2):" + Transition(frame.Color, ImageLayout::Undefined, ImageLayout::ColorAttachment) +
                Discard(frame.Presents ? PipelineStage::ColorAttachmentOutput : PipelineStage::Copy) +
                Transition(frame.Depth, ImageLayout::Undefined, ImageLayout::DepthStencilAttachment) + (frame.NewDepth ? "" : Discard(depthTests)),
            std::format("BeginRendering(640x480): color {} depth {}", frame.Color, frame.Depth),
            "SetViewport(0, 0, 640, 480)",
            "SetScissor(0, 0, 640, 480)",
            "BindPipeline(3)",
            "Draw(3, 1, 0, 0)",
            "EndRendering",
            "EndLabel",
            "WriteTimestamp(1)",
            "Batch(1):" + Transition(frame.Color, ImageLayout::ColorAttachment, frame.Presents ? ImageLayout::Present : ImageLayout::TransferSource),
            "End",
        };

        if (!frame.IsMeasured) {
            std::erase_if(commands, [](const std::string &command) { return command.starts_with("WriteTimestamp"); });
        }

        return commands;
    }

    /** @brief Returns the command that bound the pipeline of the last submitted frame, and forgets all commands. */
    [[nodiscard]] std::string lastPipelineBind(MockDisplay &display) {
        const Events commands = commandsOf(display);
        const auto bind = std::ranges::find_last_if(commands, [](const std::string &command) { return command.starts_with("BindPipeline("); });

        return bind.empty() ? std::string{} : bind.front();
    }

    /** @brief Renders a frame and tells the profiler about it, as `Engine` does.
     * @returns What `Render` returned. */
    FrameResult renderMeasured(Renderer &renderer) {
        const FrameResult result = renderer.Render();

        if (FrameResult::Rendered == result) {
            VE_PROFILE_END_FRAME();
        } else {
            VE_PROFILE_SKIP_FRAME();
        }

        return result;
    }

    /** @brief Returns the arguments of every event with this name, in order. */
    [[nodiscard]] std::vector<u64> argumentsOf(const MockDisplay &display, std::string_view name) {
        std::vector<u64> arguments;

        for (const std::string &event : display.Events) {
            if (event.starts_with(name) && '(' == event[name.size()]) arguments.push_back(std::stoull(event.substr(name.size() + 1)));
        }

        return arguments;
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
    REQUIRE(display.Events.empty());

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
        REQUIRE(commandsOf(display) == triangleCommands({ .Color = frame % 3 + 1, .Depth = 1, .NewDepth = 0 == frame }));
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

    // More skipped frames than slots, so each slot would be affected. Only the swapchain is replaced.
    for (u32 frame = 0; frame < 4; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.GetStatistics().FrameIndex == 3);
        REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "Wait(2)", "Acquire(0)" });
    }

    display.FailAcquire = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(renderer.GetStatistics().FrameIndex == 4);
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "Wait(2)", "Acquire(1)", "Submit(4)", "Present(1)" });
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
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "Wait(0)", "Acquire(2)", "Submit(2)", "Present(2)" });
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
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.ImposedSize = Extent2D{ 1280, 960 };

    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedImages.size() == 1);
    REQUIRE(display.CreatedImages.back().Extents == Extent3D{ 1280, 960, 1 });

    display.ImposedSize = Extent2D{ 200, 150 };
    renderer.OnFrameBufferResized(Extent2D{ 100, 75 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedImages.size() == 2);
    REQUIRE(display.CreatedImages.back().Extents == Extent3D{ 200, 150, 1 });

    // And the window's own size, when the window system doesn't choose one.
    display.ImposedSize = Extent2D{};
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedImages.size() == 3);
    REQUIRE(display.CreatedImages.back().Extents == Extent3D{ 300, 200, 1 });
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
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "Wait(0)", "Acquire(2)", "Submit(2)", "Present(2)" });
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
    REQUIRE(eventsOf(display) == Events{ "Recreate(640)", "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });
}

TEST_CASE("RendererImpl - tries again on the next frame after recreating fails", "[renderer]") {
    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
    display.Events.clear();
    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });

    display.FailRecreate = true;
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "Recreate(300)" });

    display.FailRecreate = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(eventsOf(display) == Events{ "Recreate(300)", "Wait(0)", "Acquire(1)", "Submit(1)", "Present(1)" });

    REQUIRE_FALSE(renderer.DeviceLost());
}

TEST_CASE("RendererImpl - a frame without its depth image is still presented, and the next one tries again", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };

    // From the first frame on, or after a resize, which needs a depth image of another size.
    const bool resized = GENERATE(true, false);
    CAPTURE(resized);
    display.FailCreateImage = !resized;
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    if (resized) {
        display.ImposedSize = Extent2D{ 300, 200 };
        renderer.OnFrameBufferResized(Extent2D{ 300, 200 });
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        display.ImposedSize = {};
        renderer.OnFrameBufferResized(Extent2D{ 640, 480 });
    }

    const u32 framesBefore = resized ? 1 : 0;
    display.FailCreateImage = true;
    (void)commandsOf(display);
    (void)eventsOf(display);

    // More frames than slots, so each slot is affected.
    for (u32 frame = framesBefore; frame < framesBefore + 4; ++frame) {
        CAPTURE(frame);
        const u32 image = frame % 3 + 1;

        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.GetStatistics().FrameIndex == frame + 1);

        // The window's image must still become presentable.
        REQUIRE(commandsOf(display) ==
                Events{ "Begin",
                        "Batch(1):" + Transition(image, ImageLayout::Undefined, ImageLayout::Present) + Discard(PipelineStage::ColorAttachmentOutput),
                        "End" });

        const Events events = eventsOf(display);
        REQUIRE(events.size() >= 3);
        REQUIRE(Events(events.end() - 3, events.end()) ==
                Events{ std::format("Acquire({})", image), std::format("Submit({})", frame + 1), std::format("Present({})", image) });
        REQUIRE_FALSE(std::ranges::any_of(events, [](const std::string &event) { return event.starts_with("CreateImage"); }));
    }

    display.FailCreateImage = false;

    const u32 frame = framesBefore + 4;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(commandsOf(display) == triangleCommands({ .Color = frame % 3 + 1, .Depth = framesBefore + 1, .NewDepth = true }));
    REQUIRE_FALSE(renderer.DeviceLost());
}

TEST_CASE("RendererImpl - the statistics say what the last submitted frame consisted of", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const RendererStatistics &statistics = renderer.GetStatistics();
    constexpr u64 depthBytes = 640 * 480 * 4;
    constexpr u64 resizedDepthBytes = 100 * 50 * 4;
    const auto requireTriangle = [&statistics](u64 transientBytes) {
        REQUIRE(statistics.Graph.PassesDeclared == 1);
        REQUIRE(statistics.Graph.PassesCulled == 0);
        REQUIRE(statistics.Commands == CommandCounts{ .DrawCalls = 1, .BarrierBatches = 2, .PipelineBinds = 1 });
        REQUIRE(statistics.TransientBytes == transientBytes);
    };

    REQUIRE(statistics.Graph.PassesDeclared == 0);
    REQUIRE(statistics.Graph.PassesCulled == 0);
    REQUIRE(statistics.Commands == CommandCounts{});
    REQUIRE(statistics.TransientBytes == 0);

    // More frames than slots: no frame adds to the one before it.
    for (u32 frame = 0; frame < 5; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        requireTriangle(depthBytes);
    }

    display.FailAcquire = true;
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    requireTriangle(depthBytes);
    display.FailAcquire = false;

    // The old depth image stays for eight more frames, in case its size comes back.
    renderer.OnFrameBufferResized(Extent2D{ 100, 50 });

    for (u32 frame = 0; frame < 8; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        requireTriangle(depthBytes + resizedDepthBytes);
    }

    REQUIRE(renderer.Render() == FrameResult::Rendered);
    requireTriangle(resizedDepthBytes);
}

TEST_CASE("RendererImpl - the statistics of a frame without memory have its passes, but nothing that they would have recorded", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.FailCreateImage = true;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const RendererStatistics &statistics = renderer.GetStatistics();
    REQUIRE(renderer.Render() == FrameResult::Skipped);
    REQUIRE(statistics.FrameIndex == 1);
    REQUIRE(statistics.Graph.PassesDeclared == 1);
    REQUIRE(statistics.Graph.PassesCulled == 0);
    REQUIRE(statistics.TransientBytes == 0);

    // The barrier that makes the window's image presentable.
    REQUIRE(statistics.Commands == CommandCounts{ .BarrierBatches = 1 });

    display.FailCreateImage = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(statistics.Graph.PassesDeclared == 1);
    REQUIRE(statistics.Graph.PassesCulled == 0);
    REQUIRE(statistics.TransientBytes == 640 * 480 * 4);
    REQUIRE(statistics.Commands == CommandCounts{ .DrawCalls = 1, .BarrierBatches = 2, .PipelineBinds = 1 });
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
        // Presenting would wait forever, because a failed submit signals nothing.
        { "Submit", { "Wait(0)", "Acquire(1)", "Submit(1)" } },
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
        REQUIRE(eventsOf(display) == Events{ "CreateImage(1)" });

        for (u32 frame = 0; frame < 4; ++frame) {
            CAPTURE(frame);
            REQUIRE(renderer.Render() == FrameResult::Rendered);

            REQUIRE(display.SubmittedLists == std::vector<usize>(frame + 1, 1));
            REQUIRE(commandsOf(display) == triangleCommands({ .Color = 1, .Depth = 2, .NewDepth = 0 == frame, .Presents = false }));
        }

        display.Events.clear();
    }

    std::ranges::sort(display.Events);
    REQUIRE(display.Events == Events{ "DestroyImage(1)", "DestroyImage(2)" });
}

TEST_CASE("RendererImpl - without a window, creates images of the configured size that can be drawn into and copied", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(headlessInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const Extent3D size{ 640, 480, 1 };
    const TextureDescriptor color{ .Extents = size, .Format = Format::BGRA8Unorm, .Usage = TextureUsage::RenderTarget | TextureUsage::CopySrc };
    const TextureDescriptor depth{ .Extents = size, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };

    REQUIRE(display.CreatedImages == std::vector{ color });
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(display.CreatedImages == std::vector{ color, depth });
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
    const TemporaryDirectory shaders;
    MockDisplay display;

    {
        RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
        REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        for (u32 size = 100; size < 105; ++size) {
            renderer.OnFrameBufferResized(Extent2D{ size, size });
            REQUIRE(renderer.Render() == FrameResult::Rendered);
        }

        REQUIRE(argumentsOf(display, "CreateImage") == std::vector<u64>{ 1, 2, 3, 4, 5, 6 });
        REQUIRE(argumentsOf(display, "DestroyImage").empty());

        // The old ones stay for a while in case the size comes back, and then until the GPU has finished with them.
        for (u32 frame = 0; frame < 12; ++frame) {
            REQUIRE(renderer.Render() == FrameResult::Rendered);
        }

        REQUIRE(argumentsOf(display, "CreateImage").size() == 6);
        REQUIRE(argumentsOf(display, "DestroyImage") == std::vector<u64>{ 1, 2, 3, 4, 5 });
    }

    // Each one is destroyed exactly once, the last with the renderer.
    REQUIRE(argumentsOf(display, "DestroyImage") == argumentsOf(display, "CreateImage"));
}

TEST_CASE("RendererImpl - destroys an old depth image only after waiting for the last frame that used it", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    // The third submit is the last that uses image 1.
    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    renderer.OnFrameBufferResized(Extent2D{ 300, 200 });

    for (u32 frame = 0; frame < 15; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    const auto destroyed = std::ranges::find(display.Events, std::string("DestroyImage(1)"));
    REQUIRE(destroyed != display.Events.end());
    REQUIRE(std::ranges::contains(display.Events.begin(), destroyed, std::string("Wait(3)")));
}

TEST_CASE("RendererImpl - without a window, doesn't start without its color image", "[renderer]") {
    MockDisplay display;
    display.MaxImages = 0;

    RendererImpl<MockBackend> renderer{ headlessInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::FailedToCreateVulkanImage);
    REQUIRE(display.Events.empty());
}

TEST_CASE("RendererImpl - without a window, skips every frame that has no memory for the depth image", "[renderer]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.MaxImages = 1;

    {
        RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(headlessInfo(display), shaders) };
        REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
        REQUIRE(eventsOf(display) == Events{ "CreateImage(1)" });

        for (u32 frame = 0; frame < 3; ++frame) {
            CAPTURE(frame);
            REQUIRE(renderer.Render() == FrameResult::Skipped);

            // The image can still be copied.
            REQUIRE(commandsOf(display) ==
                    Events{ "Begin", "Batch(1):" + Transition(1, ImageLayout::Undefined, ImageLayout::TransferSource) + Discard(PipelineStage::Copy), "End" });
        }

        display.MaxImages = 2;
        REQUIRE(renderer.Render() == FrameResult::Rendered);
        REQUIRE(commandsOf(display) == triangleCommands({ .Color = 1, .Depth = 2, .NewDepth = true, .Presents = false }));
        display.Events.clear();
    }

    std::ranges::sort(display.Events);
    REQUIRE(display.Events == Events{ "DestroyImage(1)", "DestroyImage(2)" });
}

#if VE_PROFILING

using Vulkyrie::Tests::FindRow;
using Vulkyrie::Tests::GetRow;
using Vulkyrie::Tests::ProfilerSession;

TEST_CASE("RendererImpl - measures nothing until the profiler is turned on", "[renderer][profiler]") {
    // Forgets what other tests measured.
    Profiler::SetEnabled(true);
    Profiler::SetEnabled(false);

    const TemporaryDirectory shaders;
    MockDisplay display;
    display.TimestampMs = { 1.0F, 2.0F };
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < 6; ++frame) {
        REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
        REQUIRE(commandsOf(display) == triangleCommands({ .Color = frame % 3 + 1, .Depth = 1, .NewDepth = 0 == frame }));
    }

    REQUIRE(Profiler::Rows().empty());
    REQUIRE(Profiler::Frame().Total.Count() == 0);
    REQUIRE(Profiler::Frame().Cpu.Count() == 0);
    REQUIRE(Profiler::Frame().Gpu.Count() == 0);

    // Not even an unused pool.
    REQUIRE(display.CreatedTimestampPools.empty());
    REQUIRE(display.TimestampReads == 0);
    REQUIRE(display.TimestampResets.empty());
}

TEST_CASE("RendererImpl - reports the GPU's times of a frame when its slot comes round again", "[renderer][profiler]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;
    const FrameTimes &times = Profiler::Frame();
    const u32 slots = MockTriangleBackend::kFramesInFlight;

    for (u32 frame = 0; frame < slots; ++frame) {
        REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
        REQUIRE(commandsOf(display) == triangleCommands({ .Color = frame + 1, .Depth = 1, .NewDepth = 0 == frame, .IsMeasured = true }));
        REQUIRE(times.Gpu.Count() == 0);
    }

    for (u32 frame = 0; frame < 3; ++frame) {
        CAPTURE(frame);
        const f32 gpuMs = 1.5F + static_cast<f32>(frame);
        display.TimestampMs = { 10.0F, 10.0F + gpuMs };
        REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);

        REQUIRE(times.Gpu.Count() == frame + 1);
        REQUIRE(times.Gpu.Latest() == gpuMs);

        const ProfileRow &triangle = GetRow("Triangle");
        REQUIRE(triangle.Gpu.Count() == frame + 1);
        REQUIRE(triangle.Gpu.Latest() == gpuMs);

        // The CPU's times don't have to wait. Only the first frame is missing, which started before the profiler was turned on.
        REQUIRE(triangle.Cpu.Count() == slots + frame);
        REQUIRE(triangle.Cpu.Latest() > 0.0F);
        REQUIRE(triangle.Calls == 1);
    }

    // One per slot, for the start of one list and the end of one pass.
    REQUIRE(display.CreatedTimestampPools == std::vector<u32>(slots, 2));
}

TEST_CASE("RendererImpl - keeps its times when measuring stops, and forgets them when it starts again", "[renderer][profiler]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.TimestampMs = { 1.0F, 2.0F };
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const FrameTimes &times = Profiler::Frame();
    const auto renderFrames = [&renderer](u32 count) {
        for (u32 frame = 0; frame < count; ++frame) {
            REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
        }
    };

    const ProfilerSession session;
    renderFrames(6);
    REQUIRE(times.Total.Count() == 5);
    REQUIRE(times.Gpu.Count() == 4);

    Profiler::SetEnabled(false);
    const u32 reads = display.TimestampReads;
    renderFrames(6);
    REQUIRE(times.Total.Count() == 5);
    REQUIRE(times.Cpu.Count() == 5);
    REQUIRE(times.Gpu.Count() == 4);
    REQUIRE(GetRow("Triangle").Gpu.Count() == 4);

    // The last two measured frames are thrown away without being read, but their pools are emptied for the next time.
    REQUIRE(display.TimestampReads == reads);
    REQUIRE(display.TimestampResets == std::vector<u32>(6, 2));

    Profiler::SetEnabled(true);
    REQUIRE(times.Total.Count() == 0);
    REQUIRE(times.Cpu.Count() == 0);
    REQUIRE(times.Gpu.Count() == 0);
    REQUIRE(Profiler::Rows().empty());

    // The time without measuring isn't a frame.
    renderFrames(1);
    REQUIRE(times.Total.Count() == 0);
    renderFrames(3);
    REQUIRE(times.Total.Count() == 3);
    REQUIRE(times.Gpu.Count() == 2);
    REQUIRE(GetRow("Triangle").Gpu.Count() == 2);
    REQUIRE(display.CreatedTimestampPools.size() == MockTriangleBackend::kFramesInFlight);
}

TEST_CASE("RendererImpl - a frame that runs no pass reports no pass times", "[renderer][profiler]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    display.FailCreateImage = true;
    display.TimestampMs = { 1.0F, 2.0F };
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;

    for (u32 frame = 0; frame < 5; ++frame) {
        REQUIRE(renderMeasured(renderer) == FrameResult::Skipped);
    }

    REQUIRE(Profiler::Frame().Total.Count() == 0);
    REQUIRE(Profiler::Frame().Gpu.Count() == 0);
    REQUIRE(Profiler::Rows().empty());
    REQUIRE(display.TimestampReads == 0);
}

TEST_CASE("RendererImpl - no frame's time includes a skipped one", "[renderer][profiler]") {
    using std::chrono::milliseconds;

    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;
    const TimeHistory &times = Profiler::Frame().Total;
    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    REQUIRE(times.Count() == 0);
    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    REQUIRE(times.Count() == 1);

    // Skipped at the swapchain, then before it, as while the window is hidden.
    display.FailAcquire = true;
    display.ImageWait = milliseconds{ 50 };
    REQUIRE(renderMeasured(renderer) == FrameResult::Skipped);
    renderer.OnFrameBufferResized(Extent2D{ 0, 0 });
    REQUIRE(renderMeasured(renderer) == FrameResult::Skipped);
    REQUIRE(times.Count() == 1);

    renderer.OnFrameBufferResized(Extent2D{ 640, 480 });
    display.FailAcquire = false;
    display.ImageWait = {};

    const auto start = std::chrono::steady_clock::now();
    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    const std::chrono::duration<f32, std::milli> elapsed = std::chrono::steady_clock::now() - start;

    // Without the 50 ms, however slow the machine is.
    REQUIRE(times.Count() == 2);
    REQUIRE(times.Latest() < elapsed.count() + 25.0F);

    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    REQUIRE(times.Count() == 3);
    REQUIRE(Profiler::Frame().Cpu.Count() == 3);
}

TEST_CASE("RendererImpl - the CPU's time leaves out waiting for the GPU and for the window's image", "[renderer][profiler]") {
    using std::chrono::milliseconds;

    MockDisplay display;
    RendererImpl<MockBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;
    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);

    display.GpuWait = GENERATE(milliseconds{ 0 }, milliseconds{ 20 });
    display.ImageWait = GENERATE(milliseconds{ 0 }, milliseconds{ 20 });
    const f32 waited = static_cast<f32>((display.GpuWait + display.ImageWait).count());

    // The application's own work between two frames does count.
    std::this_thread::sleep_for(milliseconds{ 10 });
    REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);

    // Sleeping may take longer than asked for, but never less. The margin is for rounding.
    constexpr f32 margin = 0.01F;
    const FrameTimes &times = Profiler::Frame();
    REQUIRE(times.Total.Count() == 1);
    REQUIRE(times.Cpu.Count() == 1);
    REQUIRE(times.Total.Latest() - times.Cpu.Latest() >= waited - margin);
    REQUIRE(times.Cpu.Latest() >= 10.0F - margin);

    // The rows tell the two apart.
    REQUIRE(GetRow("Renderer - Wait for the GPU").Cpu.Latest() >= static_cast<f32>(display.GpuWait.count()) - margin);
    REQUIRE(GetRow("Renderer - Wait for the window").Cpu.Latest() >= static_cast<f32>(display.ImageWait.count()) - margin);
}

TEST_CASE("RendererImpl - without GPU times, still reports the CPU's", "[renderer][profiler]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;

    for (u32 frame = 0; frame < 5; ++frame) {
        REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    }

    REQUIRE(Profiler::Frame().Total.Count() == 4);
    REQUIRE(Profiler::Frame().Gpu.Count() == 0);
    REQUIRE(GetRow("Triangle").Gpu.Count() == 0);
    REQUIRE(GetRow("Triangle").Cpu.Count() == 4);
}

TEST_CASE("RendererImpl - each of its steps has a row, and runs once per frame", "[renderer][profiler]") {
    const TemporaryDirectory shaders;
    MockDisplay display;
    const bool headless = GENERATE(false, true);
    CAPTURE(headless);
    RendererImpl<MockTriangleBackend> renderer{ withTriangleShaders(headless ? headlessInfo(display) : windowedInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    const ProfilerSession session;

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderMeasured(renderer) == FrameResult::Rendered);
    }

    for (const std::string_view name : { "Renderer", "Renderer - Wait for the GPU", "Renderer - Submit", "Frame graph - Compile", "Frame graph - Record" }) {
        CAPTURE(name);
        REQUIRE(GetRow(name).Calls == 1);
        REQUIRE(GetRow(name).Cpu.Count() == 2);
        REQUIRE(GetRow(name).Cpu.Latest() <= GetRow("Renderer").Cpu.Latest());
    }

    for (const std::string_view name : { "Renderer - Wait for the window", "Renderer - Present" }) {
        CAPTURE(name);
        REQUIRE((nullptr != FindRow(name)) == !headless);
    }
}

#endif

TEST_CASE("RendererImpl - a frame allocates nothing after the first few", "[renderer][alloc]") {
#if VE_PROFILING
    const bool measured = GENERATE(false, true);
    CAPTURE(measured);
#endif

    const TemporaryDirectory shaders;
    MockDisplay display;
    display.TimestampMs = { 1.0F, 2.0F };
    RendererImpl<MockSilentTriangleBackend> renderer{ withTriangleShaders(headlessInfo(display), shaders) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

#if VE_PROFILING
    std::optional<ProfilerSession> session;
    if (measured) session.emplace();
#endif

    // Returns how many were drawn. A check in here would allocate itself, if Catch2 also shows those that pass.
    const auto renderFrames = [&](u32 count) {
        return std::ranges::count_if(std::views::iota(0U, count), [&](u32) { return FrameResult::Rendered == renderMeasured(renderer); });
    };

    REQUIRE(renderFrames(10) == 10);

    // The display writes down what the frames do. That isn't the renderer's memory, so make room for it first.
    display.Events.reserve(display.Events.size() + 1000);
    display.SubmittedLists.reserve(display.SubmittedLists.size() + 1000);
    display.TimestampResets.reserve(display.TimestampResets.size() + 1000);
    const auto allocated = [] {
        const auto bytes = [](u32 tag) { return MemoryTracker::TotalAllocated(static_cast<MemoryTag>(tag)); };

        return std::ranges::fold_left(std::views::iota(0U, MemoryTagCount) | std::views::transform(bytes), i64{ 0 }, std::plus{});
    };
    const i64 before = allocated();
    const auto rendered = renderFrames(100);
    const i64 after = allocated();
    REQUIRE(rendered == 100);
    REQUIRE(after == before);

#if VE_PROFILING
    if (measured) REQUIRE(Profiler::Frame().Gpu.Count() == 108);
#endif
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
        REQUIRE(lastPipelineBind(display) == "BindPipeline(3)");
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

    const std::string firstBind = lastPipelineBind(display);
    REQUIRE(firstBind == "BindPipeline(3)");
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

    const std::string secondBind = lastPipelineBind(display);
    REQUIRE_FALSE(secondBind.empty());
    REQUIRE(secondBind != firstBind);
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
    REQUIRE(lastPipelineBind(display) == "BindPipeline(3)");
}
