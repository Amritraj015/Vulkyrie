#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import vulkyrie;
import tests.support.profiler_session;
import tests.support.test_options;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::SkipWithoutGpu;
using Vulkyrie::Tests::TestOptions;

namespace {

    /** @brief What `DescribeApplication` does in the current test. */
    std::function<ApplicationDescription(CommandLineArgs &)> sDescribe;

    /** @brief Returns settings for a small window, on the GPU that `--device` names. */
    [[nodiscard]] ApplicationSettings makeSettings() {
        ApplicationSettings settings{};
        settings.GeneralSettings.Name = "Engine tests";
        settings.GraphicsSettings.WindowDimensions = Extent2D{ 64, 64 };
        settings.GraphicsSettings.DeviceName = TestOptions::sDeviceName;

        return settings;
    }

    /** @brief Runs the engine with a hidden window. Skips the test if the machine has no display or no suitable GPU.
     * @param create Creates the application.
     * @returns The result of `Engine::Run`. */
    [[nodiscard]] StatusCode runEngine(std::function<Scope<Application>()> create) {
        if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
        if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

        // The engine sets other hints but not this one. It stays in effect until the engine shuts GLFW down.
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

        sDescribe = [&](CommandLineArgs &) { return ApplicationDescription{ .Settings = makeSettings(), .Create = create }; };
        const StatusCode status = Engine::Run({});
        sDescribe = nullptr;

        SkipWithoutGpu(status);

        return status;
    }

    /** @brief Returns whether GLFW is initialized. It is, as long as an engine has a window. */
    [[nodiscard]] bool isGlfwRunning() {
        static_cast<void>(glfwGetError(nullptr));
        static_cast<void>(glfwGetTime());

        return GLFW_NOT_INITIALIZED != glfwGetError(nullptr);
    }

    [[nodiscard]] GLFWwindow *engineWindow() {
        return static_cast<GLFWwindow *>(Engine::GetSingleton().GetWindowHandle());
    }

    /** @brief Calls the callback that GLFW calls when the user clicks the close button of the window. */
    void closeWindow() {
        const GLFWwindowclosefun callback = glfwSetWindowCloseCallback(engineWindow(), nullptr);
        glfwSetWindowCloseCallback(engineWindow(), callback);
        callback(engineWindow());
    }

    /** @brief Calls the callback that GLFW calls when the size of the window in pixels changes. */
    void resizeFramebuffer() {
        const GLFWframebuffersizefun callback = glfwSetFramebufferSizeCallback(engineWindow(), nullptr);
        glfwSetFramebufferSizeCallback(engineWindow(), callback);
        callback(engineWindow(), 64, 64);
    }

    /** @brief A layer that calls a function in every update. The function receives the number of the update, which
     * starts at 0. */
    class UpdateLayer final : public Layer {
    public:
        explicit UpdateLayer(std::function<void(u32, Timestep)> onUpdate)
            : mOnUpdate(std::move(onUpdate)) {
        }

        void OnUpdate(Timestep deltaTime) override {
            mOnUpdate(mUpdates++, deltaTime);
        }

    private:
        std::function<void(u32, Timestep)> mOnUpdate;
        u32 mUpdates = 0;
    };

    /** @brief Returns an application with one `UpdateLayer`. */
    [[nodiscard]] Scope<Application> makeApplication(std::function<void(u32, Timestep)> onUpdate) {
        Scope<Application> application = CreateScope<Application>();
        application->PushLayer<UpdateLayer>(std::move(onUpdate));

        return application;
    }

    /** @brief Records which of its functions the engine calls, and whether the window exists at that time. Stops the
     * engine in its third update. */
    class RecordingLayer final : public Layer {
    public:
        explicit RecordingLayer(std::vector<std::string> &calls)
            : mCalls(calls) {
            mCalls.emplace_back(nullptr != engineWindow() ? "layer created, with window" : "layer created, without window");
        }

        ~RecordingLayer() override {
            mCalls.emplace_back(nullptr != engineWindow() ? "layer destroyed, with window" : "layer destroyed, without window");
        }

        void OnAttached() override {
            mCalls.emplace_back("attached");
        }

        void OnUpdate(Timestep) override {
            mCalls.emplace_back("update");

            if (++mUpdates == 3) Engine::GetSingleton().Stop();
        }

        void OnDetached() override {
            mCalls.emplace_back(nullptr != engineWindow() ? "detached, with window" : "detached, without window");
        }

    private:
        std::vector<std::string> &mCalls;
        u32 mUpdates = 0;
    };

    /** @brief Stands for an object that an app keeps as a member. Records when it is created and destroyed. */
    class RecordingMember final {
    public:
        explicit RecordingMember(std::vector<std::string> &calls)
            : mCalls(calls) {
            mCalls.emplace_back(nullptr != engineWindow() ? "app created, with window" : "app created, without window");
        }

        VE_DELETE_MOVE_AND_COPY(RecordingMember);

        ~RecordingMember() {
            mCalls.emplace_back(nullptr != engineWindow() ? "app destroyed, with window" : "app destroyed, without window");
        }

    private:
        std::vector<std::string> &mCalls;
    };

    /** @brief Pushes a `RecordingLayer`. */
    class RecordingApplication final : public Application {
    public:
        explicit RecordingApplication(std::vector<std::string> &calls)
            : mMember(calls) {
            PushLayer<RecordingLayer>(calls);
        }

    private:
        RecordingMember mMember;
    };

    /** @brief Records when it is attached, suspended, resumed and detached. */
    class NamedLayer : public Layer {
    public:
        NamedLayer(std::string name, std::vector<std::string> &calls)
            : mName(std::move(name))
            , mCalls(calls) {
        }

        void OnAttached() override {
            mCalls.push_back(mName + " attached");
        }

        void OnSuspended() override {
            mCalls.push_back(mName + " suspended");
        }

        void OnResumed() override {
            mCalls.push_back(mName + " resumed");
        }

        void OnDetached() override {
            mCalls.push_back(mName + " detached");
        }

    private:
        std::string mName;
        std::vector<std::string> &mCalls;
    };

    class WorldLayer final : public NamedLayer {
        using NamedLayer::NamedLayer;
    };

    class MenuOverlay final : public NamedLayer {
        using NamedLayer::NamedLayer;
    };

    /** @brief Changes the other layers of the application, one step per frame, and then stops the engine. */
    class DirectorLayer final : public Layer {
    public:
        DirectorLayer(Application &application, std::vector<std::string> &calls)
            : mApplication(application)
            , mCalls(calls) {
        }

        void OnUpdate(Timestep) override {
            switch (mFrame++) {
                case 0:
                    mApplication.PushLayer<WorldLayer>("world", mCalls);
                    mApplication.PushOverlay<MenuOverlay>("menu", mCalls);
                    // Changes to the layers only take effect in the next frame.
                    mSawExpected = !mApplication.HasLayer<WorldLayer>() && nullptr == mApplication.GetLayer<MenuOverlay>();
                    break;
                case 1:
                    mSawExpected &= mApplication.HasLayer<WorldLayer>() && nullptr != mApplication.GetLayer<MenuOverlay>();
                    mApplication.SuspendLayer<WorldLayer>();
                    break;
                case 2:
                    // The layer is suspended now. It is still in the stack, but it isn't active.
                    mSawExpected &= mApplication.HasLayer<WorldLayer>() && nullptr == mApplication.GetLayer<WorldLayer>();
                    mApplication.ResumeLayer<WorldLayer>();
                    mApplication.PopOverlay<MenuOverlay>();
                    break;
                case 3:
                    mSawExpected &= nullptr != mApplication.GetLayer<WorldLayer>() && nullptr == mApplication.GetLayer<MenuOverlay>();
                    mApplication.PopLayer<WorldLayer>();
                    break;
                default:
                    mSawExpected &= !mApplication.HasLayer<WorldLayer>();
                    mCalls.emplace_back(mSawExpected ? "as expected" : "not as expected");
                    Engine::GetSingleton().Stop();
                    break;
            }
        }

    private:
        Application &mApplication;
        std::vector<std::string> &mCalls;
        u32 mFrame = 0;
        bool mSawExpected = false;
    };

    /** @brief Pushes a `DirectorLayer` and passes the application to it. */
    class DirectedApplication final : public Application {
    public:
        explicit DirectedApplication(std::vector<std::string> &calls) {
            PushLayer<DirectorLayer>(*this, calls);
        }
    };

    /** @brief The functions that the following tests replace, and how often they were called. */
    PFN_vkCreateSwapchainKHR sCreateSwapchain = nullptr;
    u32 sSwapchainCount = 0;

    VKAPI_ATTR VkResult VKAPI_CALL countingCreateSwapchain(VkDevice device,
                                                           const VkSwapchainCreateInfoKHR *info,
                                                           const VkAllocationCallbacks *allocator,
                                                           VkSwapchainKHR *swapchain) {
        ++sSwapchainCount;

        return sCreateSwapchain(device, info, allocator, swapchain);
    }

    u32 sPresentCount = 0;

    VKAPI_ATTR VkResult VKAPI_CALL failingSubmit(VkQueue, u32, const VkSubmitInfo2 *, VkFence) {
        return VK_ERROR_DEVICE_LOST;
    }

    VKAPI_ATTR VkResult VKAPI_CALL countingFailingPresent(VkQueue, const VkPresentInfoKHR *) {
        ++sPresentCount;

        return VK_ERROR_DEVICE_LOST;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingAcquire(VkDevice, VkSwapchainKHR, u64, VkSemaphore, VkFence, u32 *) {
        return VK_ERROR_DEVICE_LOST;
    }

} // namespace

ApplicationDescription DescribeApplication(CommandLineArgs &commandLineArgs) {
    return sDescribe(commandLineArgs);
}

TEST_CASE("Engine - an argument that nobody takes ends the program before anything starts", "[application][engine]") {
    const char *const mistake = GENERATE("--levl=town", "--validation=maybe", "level");
    const std::array<const char *, 4> arguments{ "./sandbox", "--level=town", "--validation=off", mistake };
    std::string level;
    bool wasCreated = false;

    sDescribe = [&](CommandLineArgs &commandLineArgs) {
        level = commandLineArgs.Take("--level").value_or("");

        return ApplicationDescription{ .Settings = makeSettings(), .Create = [&wasCreated] {
                                          wasCreated = true;
                                          return CreateScope<Application>();
                                      } };
    };

    glfwTerminate();

    REQUIRE(StatusCode::InvalidCommandLineArgs == Engine::Run(arguments));
    REQUIRE(level == "town");
    REQUIRE_FALSE(wasCreated);
    REQUIRE_FALSE(isGlfwRunning());
}

TEST_CASE("Engine - the app's own argument can change its settings and reach the application", "[application][engine][gpu]") {
    const std::array<const char *, 2> arguments{ "./tests", "--level=town" };
    std::string received;
    Extent2D dimensions{};

    // Run the engine once first. This skips the test on a machine without a display or a GPU, which the run below can't
    // do.
    REQUIRE(StatusCode::Successful == runEngine([] { return makeApplication([](u32, Timestep) { Engine::GetSingleton().Stop(); }); }));

    sDescribe = [&](CommandLineArgs &commandLineArgs) {
        const std::string level{ commandLineArgs.Take("--level").value_or("menu") };
        ApplicationSettings settings = makeSettings();
        settings.GraphicsSettings.WindowDimensions = "town" == level ? Extent2D{ 96, 64 } : Extent2D{ 64, 64 };

        return ApplicationDescription{ .Settings = settings, .Create = [&received, &dimensions, level] {
                                          received = level;
                                          dimensions = Engine::GetSingleton().GetWindowDimensions();
                                          Engine::GetSingleton().Stop();

                                          return CreateScope<Application>();
                                      } };
    };

    REQUIRE(GLFW_TRUE == glfwInit());
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

    REQUIRE(StatusCode::Successful == Engine::Run(arguments));
    REQUIRE(received == "town");
    REQUIRE(dimensions == Extent2D{ 96, 64 });
}

TEST_CASE("Engine - a description without Create ends the program before anything starts", "[application][engine]") {
    sDescribe = [](CommandLineArgs &) { return ApplicationDescription{ .Settings = makeSettings(), .Create = nullptr }; };

    glfwTerminate();

    REQUIRE(StatusCode::InvalidApplication == Engine::Run({}));
    REQUIRE_FALSE(isGlfwRunning());
}

TEST_CASE("Engine - starts window, renderer, application and layers in this order, and destroys them in reverse", "[application][engine][gpu]") {
    std::vector<std::string> calls;

    REQUIRE(StatusCode::Successful == runEngine([&] { return CreateScope<RecordingApplication>(calls); }));
    REQUIRE(calls == std::vector<std::string>{ "app created, with window",
                                               "layer created, with window",
                                               "attached",
                                               "update",
                                               "update",
                                               "update",
                                               "detached, with window",
                                               "layer destroyed, with window",
                                               "app destroyed, with window" });
    REQUIRE_FALSE(isGlfwRunning());
}

TEST_CASE("Engine - everything works in the application's constructor", "[application][engine][gpu]") {
    Extent2D dimensions{};
    f32 time = -1.0F;

    const StatusCode status = runEngine([&] {
        Engine &engine = Engine::GetSingleton();
        dimensions = engine.GetWindowDimensions();
        time = engine.GetTime();
        engine.CaptureMouseOnFocus(false);
        engine.SetVSync(true);

        // The window can send events before there are any layers that could receive them.
        resizeFramebuffer();

        return makeApplication([](u32 update, Timestep) {
            if (2 == update) Engine::GetSingleton().Stop();
        });
    });

    REQUIRE(StatusCode::Successful == status);
    REQUIRE(dimensions == Extent2D{ 64, 64 });
    REQUIRE(time >= 0.0F);
}

#if VE_PROFILING

using Vulkyrie::Tests::FindRow;
using Vulkyrie::Tests::ProfilerSession;

namespace {

    /** @brief Reports that the window has changed, so that the engine skips the frame. */
    VKAPI_ATTR VkResult VKAPI_CALL outOfDateAcquire(VkDevice, VkSwapchainKHR, u64, VkSemaphore, VkFence, u32 *) {
        return VK_ERROR_OUT_OF_DATE_KHR;
    }

} // namespace

TEST_CASE("Engine - an application can turn measuring on in its constructor, and a layer can turn it off", "[application][engine][gpu][profiler]") {
    // The session turns the profiler off at the end, even if the test fails.
    const ProfilerSession session;
    Profiler::SetEnabled(false);

    u32 measured = 0;
    u32 measuredAfterStopping = 0;
    std::vector<std::string_view> missing;

    const StatusCode status = runEngine([&] {
        Profiler::SetEnabled(true);

        return makeApplication([&](u32 update, Timestep) {
            VE_PROFILE_SCOPE("Test - Update");

            if (4 == update) {
                measured = Profiler::Frame().Total.Count();

                for (const std::string_view name : { "Engine - Events", "Engine - Layers", "Renderer", "Test - Update" }) {
                    // Each row must have been measured exactly once in every frame that was drawn.
                    const ProfileRow *row = FindRow(name);
                    if (nullptr == row || 1 != row->Calls || measured != row->Cpu.Count()) missing.push_back(name);
                }

                Profiler::SetEnabled(false);
            } else if (8 == update) {
                measuredAfterStopping = Profiler::Frame().Total.Count();
                Engine::GetSingleton().Stop();
            }
        });
    });

    REQUIRE(StatusCode::Successful == status);

    // The exact number of frames isn't known, because a hidden window may skip some.
    REQUIRE(measured > 0);
    REQUIRE(measured == measuredAfterStopping);
    REQUIRE(missing == std::vector<std::string_view>{});
}

TEST_CASE("Engine - no frame's time includes a skipped frame, or the wait after it", "[application][engine][gpu][profiler]") {
    const ProfilerSession session;
    const TimeHistory &times = Profiler::Frame().Total;
    std::optional<FunctionOverride<PFN_vkAcquireNextImageKHR>> skip;
    std::chrono::steady_clock::time_point start{};
    u32 count = 0;
    bool wasSkippedCounted = false;
    std::vector<f32> excess;

    // The frames with even numbers are skipped.
    const StatusCode status = runEngine([&] {
        return makeApplication([&](u32 update, Timestep) {
            const auto now = std::chrono::steady_clock::now();

            if (1 == update % 2) {
                wasSkippedCounted |= times.Count() != count;
                start = now;
                skip.reset();
                return;
            }

            // Only store a result if a frame was added, because a hidden window may skip more frames than this test
            // does.
            if (times.Count() > count) excess.push_back(times.Latest() - std::chrono::duration<f32, std::milli>(now - start).count());

            count = times.Count();
            skip.emplace(vkAcquireNextImageKHR, &outOfDateAcquire);

            if (20 == update) Engine::GetSingleton().Stop();
        });
    });

    REQUIRE(StatusCode::Successful == status);
    REQUIRE_FALSE(wasSkippedCounted);
    REQUIRE_FALSE(excess.empty());

    // The wait takes 10 ms. Only the best round is checked, because other programs can slow down any of the others.
    REQUIRE(std::ranges::min(excess) < 5.0F);
}

#endif

TEST_CASE("Engine - an application that stops in its constructor gets no frame", "[application][engine][gpu]") {
    const StatusCode result = GENERATE(StatusCode::Successful, StatusCode::InvalidApplication);
    std::vector<std::string> calls;

    const StatusCode status = runEngine([&] {
        Scope<Application> application = CreateScope<RecordingApplication>(calls);
        Engine::GetSingleton().Stop(result);

        return application;
    });

    // The layer was still waiting for the first frame, so it was never attached.
    REQUIRE(result == status);
    REQUIRE(calls ==
            std::vector<std::string>{ "app created, with window", "layer created, with window", "layer destroyed, with window", "app destroyed, with window" });
}

TEST_CASE("Engine - an application that can't be created ends the program", "[application][engine][gpu]") {
    REQUIRE(StatusCode::InvalidApplication == runEngine([] { return nullptr; }));
    REQUIRE_FALSE(isGlfwRunning());

    // If the app gives a reason, the engine returns that one.
    REQUIRE(StatusCode::ShaderNotFound == runEngine([] {
                Engine::GetSingleton().Stop(StatusCode::ShaderNotFound);
                return nullptr;
            }));
}

TEST_CASE("Engine - returns the first failure that Stop is given", "[application][engine][gpu]") {
    const StatusCode status = runEngine([] {
        return makeApplication([](u32, Timestep) {
            Engine::GetSingleton().Stop();
            Engine::GetSingleton().Stop(StatusCode::ShaderNotFound);
            Engine::GetSingleton().Stop(StatusCode::InvalidApplication);
            Engine::GetSingleton().Stop();
        });
    });

    REQUIRE(StatusCode::ShaderNotFound == status);
}

TEST_CASE("Engine - creates no application without a GPU to run on", "[application][engine][gpu]") {
    // Both the setting of the application and the argument that replaces it must reach the renderer.
    const bool isArgument = GENERATE(false, true);
    ApplicationSettings settings = makeSettings();
    std::vector<const char *> arguments{ "./tests" };

    if (isArgument) {
        arguments.push_back("--device=no GPU has this name");
    } else {
        settings.GraphicsSettings.DeviceName = "no GPU has this name";
    }

    // Run the engine once first. Otherwise, this test couldn't distinguish the wrong name below from a machine without
    // a GPU.
    REQUIRE(StatusCode::Successful == runEngine([] { return makeApplication([](u32, Timestep) { Engine::GetSingleton().Stop(); }); }));

    bool wasCreated = false;
    sDescribe = [&](CommandLineArgs &) {
        return ApplicationDescription{ .Settings = settings, .Create = [&wasCreated] {
                                          wasCreated = true;
                                          return CreateScope<Application>();
                                      } };
    };

    REQUIRE(GLFW_TRUE == glfwInit());
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

    REQUIRE(StatusCode::NoSuitablePhysicalDeviceFound == Engine::Run(arguments));
    REQUIRE_FALSE(wasCreated);
    REQUIRE_FALSE(isGlfwRunning());
}

TEST_CASE("Engine - a lost GPU ends the program with a failure, and the layers can still save", "[application][engine][gpu]") {
    /** @brief Loses the GPU in its second update, and records whether the window still exists when it is detached. */
    class LosingLayer final : public Layer {
    public:
        LosingLayer(bool atSubmit, std::vector<std::string> &calls)
            : mCalls(calls)
            , mAtSubmit(atSubmit) {
        }

        void OnUpdate(Timestep) override {
            mCalls.emplace_back("update");

            if (++mUpdates != 2) return;

            sPresentCount = 0;
            mPresent.emplace(vkQueuePresentKHR, &countingFailingPresent);

            if (mAtSubmit) {
                mSubmit.emplace(vkQueueSubmit2, &failingSubmit);
            } else {
                mAcquire.emplace(vkAcquireNextImageKHR, &failingAcquire);
            }
        }

        void OnDetached() override {
            mCalls.emplace_back(nullptr != engineWindow() ? "detached, with window" : "detached, without window");
        }

    private:
        std::vector<std::string> &mCalls;
        std::optional<FunctionOverride<PFN_vkAcquireNextImageKHR>> mAcquire;
        std::optional<FunctionOverride<PFN_vkQueueSubmit2>> mSubmit;
        std::optional<FunctionOverride<PFN_vkQueuePresentKHR>> mPresent;
        u32 mUpdates = 0;
        bool mAtSubmit;
    };

    const bool atSubmit = GENERATE(false, true);
    std::vector<std::string> calls;

    const StatusCode status = runEngine([&] {
        Scope<Application> application = CreateScope<Application>();
        application->PushLayer<LosingLayer>(atSubmit, calls);

        return application;
    });

    REQUIRE(StatusCode::GraphicsDeviceLost == status);
    REQUIRE(calls == std::vector<std::string>{ "update", "update", "detached, with window" });

    // Presenting waits for a semaphore that nothing signals in this case, so the real function could wait forever.
    REQUIRE(0 == sPresentCount);
}

TEST_CASE("Engine - closing the window ends the program unless a layer handles the event", "[application][engine][gpu]") {
    /** @brief Closes the window in every update. It handles the event in the first two updates, but not in the third.
     */
    class ClosingLayer final : public Layer {
    public:
        explicit ClosingLayer(u32 &updates)
            : mUpdates(updates) {
        }

        void OnUpdate(Timestep) override {
            ++mUpdates;
            closeWindow();
        }

        void OnEvent(Event &event) override {
            if (EventType::WindowClosed == event.GetEventType()) event.Handled = mUpdates < 3;
        }

    private:
        u32 &mUpdates;
    };

    u32 updates = 0;

    const StatusCode status = runEngine([&] {
        Scope<Application> application = CreateScope<Application>();
        application->PushLayer<ClosingLayer>(updates);

        return application;
    });

    REQUIRE(StatusCode::Successful == status);
    REQUIRE(3 == updates);
}

TEST_CASE("Engine - a layer that handles every event can't keep the window's new size from the renderer", "[application][engine][gpu]") {
    /** @brief Handles every event, and resizes the window in its second update. */
    class GreedyLayer final : public Layer {
    public:
        void OnUpdate(Timestep) override {
            switch (mFrame++) {
                case 1:
                    sSwapchainCount = 0;
                    sCreateSwapchain = vkCreateSwapchainKHR;
                    mCreate.emplace(vkCreateSwapchainKHR, &countingCreateSwapchain);
                    resizeFramebuffer();
                    break;
                case 3:
                    Engine::GetSingleton().Stop();
                    break;
                default:
                    break;
            }
        }

        void OnEvent(Event &event) override {
            event.Handled = true;
        }

    private:
        std::optional<FunctionOverride<PFN_vkCreateSwapchainKHR>> mCreate;
        u32 mFrame = 0;
    };

    const StatusCode status = runEngine([] {
        Scope<Application> application = CreateScope<Application>();
        application->PushLayer<GreedyLayer>();

        return application;
    });

    REQUIRE(StatusCode::Successful == status);
    REQUIRE(1 == sSwapchainCount);
}

TEST_CASE("Engine - the time that starting takes isn't part of the first update", "[application][engine][gpu]") {
    f32 first = -1.0F;

    const StatusCode status = runEngine([&first] {
        // Wait longer than the longest time that an update can ever receive.
        std::this_thread::sleep_for(std::chrono::milliseconds(150));

        return makeApplication([&first](u32, Timestep deltaTime) {
            first = deltaTime.GetSeconds();
            Engine::GetSingleton().Stop();
        });
    });

    REQUIRE(StatusCode::Successful == status);
    REQUIRE(first >= 0.0F);
    REQUIRE(first < 0.1F);
}

TEST_CASE("Application - a layer changes the other layers while the engine runs", "[application][engine][gpu]") {
    std::vector<std::string> calls;

    REQUIRE(StatusCode::Successful == runEngine([&] { return CreateScope<DirectedApplication>(calls); }));
    REQUIRE(calls == std::vector<std::string>{
                         "world attached", "menu attached", "world suspended", "world resumed", "menu detached", "world detached", "as expected" });
}
