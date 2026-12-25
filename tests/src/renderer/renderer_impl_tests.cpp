#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import tests.support.mock_backend;
import vulkyrie.core.graphics_api;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.renderer.renderer;
import vulkyrie.renderer.renderer_impl;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;
using namespace Vulkyrie::RendererTests;

namespace Vulkyrie::RendererTests {

    /** @brief `MockBackend`, but the renderer draws the triangle on it. */
    struct MockTriangleBackend final : MockBackend {
        static constexpr GraphicsAPI kType = GraphicsAPI::Vulkan;
    };

    /** @brief What the renderer passed to `RecordTriangle` last. */
    struct RecordedTriangle final {
        static inline const MockCommandList *sList{ nullptr };
        static inline u32 sWindowImage{ 0 };
        static inline u32 sDepthImage{ 0 };
        static inline u32 sEndsWhileRecording{ 0 };
    };

    /** @brief Stands in for the Vulkan backend's function. The renderer finds it through the types of its arguments. */
    void RecordTriangle(MockCommandList &list, MockContext &, const MockImage &windowImage, const MockImage &depthImage) {
        RecordedTriangle::sList = &list;
        RecordedTriangle::sWindowImage = windowImage.Id;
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

    /** @brief Returns the events so far, and forgets them. */
    [[nodiscard]] Events eventsOf(MockDisplay &display) {
        return std::exchange(display.Events, {});
    }

} // namespace

TEST_CASE("RendererImpl - renders with any number of workers", "[renderer]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);
    RendererImpl<MockParallelBackend> renderer{ DeviceCreationInfo{ .WorkerCount = workerCount } };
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
    MockDisplay display;
    RendererImpl<MockTriangleBackend> renderer{ windowedInfo(display) };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < 4; ++frame) {
        CAPTURE(frame);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        REQUIRE(display.SubmittedLists == std::vector<usize>(frame + 1, 1));
        REQUIRE(RecordedTriangle::sList->Ends == RecordedTriangle::sEndsWhileRecording + 1);
        REQUIRE(RecordedTriangle::sList->Begins == RecordedTriangle::sList->Ends);
        REQUIRE(RecordedTriangle::sWindowImage == frame % 3 + 1);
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

    // More skipped frames than slots, so each slot would be affected.
    for (u32 skipped = 0; skipped < 5; ++skipped) {
        CAPTURE(skipped);
        REQUIRE(renderer.Render() == FrameResult::Skipped);
        REQUIRE(renderer.GetStatistics().FrameIndex == 3);
        REQUIRE(eventsOf(display) == Events{ "Wait(2)", "Acquire(0)" });
    }

    display.FailAcquire = false;
    REQUIRE(renderer.Render() == FrameResult::Rendered);
    REQUIRE(renderer.GetStatistics().FrameIndex == 4);
    REQUIRE(eventsOf(display) == Events{ "Wait(2)", "Acquire(1)", "Submit(4)", "Present(1)" });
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
    DeviceCreationInfo info{};
    info.WindowHandle = WindowHandle{ nullptr, &display };

    RendererImpl<MockBackend> renderer{ info };
    REQUIRE(renderer.InitializeContext() == StatusCode::Successful);

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Render() == FrameResult::Rendered);
    }

    REQUIRE(eventsOf(display) == Events{ "Wait(0)", "Submit(1)", "Wait(0)", "Submit(2)", "Wait(1)", "Submit(3)" });
}

TEST_CASE("RendererImpl - keeps exactly one depth image through any number of resizes", "[renderer]") {
    MockDisplay display;

    {
        RendererImpl<MockBackend> renderer{ windowedInfo(display) };
        REQUIRE(renderer.InitializeContext() == StatusCode::Successful);
        REQUIRE(renderer.Render() == FrameResult::Rendered);

        for (u32 size = 100; size < 105; ++size) {
            REQUIRE(renderer.OnFrameBufferResized(Extent2D{ size, size }));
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
