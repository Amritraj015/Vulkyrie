module;

#include "vulkyrie_macros.hpp"

module vulkyrie.application.application;

import std;
import vulkyrie.application.command_line_args;
import vulkyrie.core.status_codes;
import vulkyrie.jobs.job_system;
import vulkyrie.platform.platform;
import vulkyrie.platform.events.application.window_closed_event;
import vulkyrie.platform.events.event_dispatcher;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.graphics_api;
import vulkyrie.core.time_step;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.core.version;
import vulkyrie.platform.events.application.frame_buffer_resized_event;
import vulkyrie.platform.events.event;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.vulkan.vulkan_renderer;

namespace Vulkyrie {

    namespace {

        WindowProps ConvertToWindowProps(const ApplicationSettings &settings) {
            return WindowProps{
                .Dimensions = settings.GraphicsSettings.WindowDimensions,
                .Title = settings.GeneralSettings.Name,
                .EnableVSync = settings.GraphicsSettings.EnableVSync,
            };
        }

        [[nodiscard]] Scope<Renderer> CreateRenderer(const GraphicsAPI api, const DeviceCreationInfo &info) {
            switch (api) {
                case GraphicsAPI::Vulkan:
                    return CreateVulkanRenderer(info);
                case GraphicsAPI::None:
                case GraphicsAPI::Direct3D:
                    break;
            }

            return nullptr;
        }

    } // namespace

    Engine *Engine::sInstance = nullptr;

    StatusCode Engine::Run(std::span<const char *const> arguments) {
        CommandLineArgs commandLineArgs(arguments);
        ApplicationDescription description = DescribeApplication(commandLineArgs);
        const ApplicationSettings settings = ApplyEngineArguments(std::move(description.Settings), commandLineArgs);

        // The application and the engine have taken the arguments they know, so whatever is left is a mistake.
        VE_RETURN_ON_FAILURE(commandLineArgs.CheckAllTaken());

        if (nullptr == description.Create) return StatusCode::InvalidApplication;

        Engine engine;
        VE_RETURN_ON_FAILURE(engine.start(settings));

        engine.mApplication = description.Create();

        if (nullptr != engine.mApplication) {
            engine.loop();
        } else {
            engine.Stop(StatusCode::InvalidApplication);
        }

        return engine.mResult;
    }

    Engine::Engine() {
        VASSERT(nullptr == sInstance, "Engine::Run: an engine is running already.");

        sInstance = this;
    }

    Engine::~Engine() {
        if (nullptr != mApplication) {
            // Destroy the layers first. Otherwise, C++ would destroy the members of the app's own class before them,
            // and the layers may still use those members.
            mApplication->mLayers.Clear();
            mApplication.reset();
        }

        sInstance = nullptr;
    }

    StatusCode Engine::start(const ApplicationSettings &settings) {
        mPlatform = CreateScope<Platform>(ConvertToWindowProps(settings), [this](Event &event) { onEvent(event); });
        VE_RETURN_ON_FAILURE(mPlatform->CreateWindow());

        const Extent2D frameBufferSize = mPlatform->GetFrameBufferSize();
        const DeviceCreationInfo info =
            MakeDeviceCreationInfo(settings, WindowHandle{ mPlatform->GetWindowHandle(), nullptr }, frameBufferSize, JobSystem::WorkerCount());

        VINFO("Application           | {} ({})", settings.GeneralSettings.Name, settings.GeneralSettings.Version.ToString());
        VINFO("Engine                | {} (v{})", kEngineName.Data(), kEngineVersionString.Data());
        VINFO("Window Dimensions     | {} x {}", mPlatform->GetWindowSize().Width, mPlatform->GetWindowSize().Height);
        VINFO("Framebuffer Size      | {} x {}", frameBufferSize.Width, frameBufferSize.Height);
        VINFO("Enable V-Sync         | {}", settings.GraphicsSettings.EnableVSync);
        VINFO("Enable Validation     | {}", info.ValidationSettings.Enabled);
        VINFO("Enable Debug Names    | {}", info.EnableDebugNames || info.ValidationSettings.Enabled);

        mRenderer = CreateRenderer(settings.GraphicsSettings.API, info);

        if (nullptr == mRenderer) return StatusCode::UnsupportedGraphicsAPI;

        return mRenderer->InitializeContext();
    }

    void Engine::loop() {
        auto lastFrameTime = std::chrono::steady_clock::now();

        while (mRunning) {
            {
                VE_PROFILE_SCOPE("Engine - Events");

                // Handle the events of the window.
                mPlatform->PollEvents();
            }

            {
                VE_PROFILE_SCOPE("Engine - Layers");

                // Process any pending layer operations.
                mApplication->mLayers.ProcessQueuedOperations();

                // Calculate the time since the last frame.
                const auto time = std::chrono::steady_clock::now();
                // Clamp the delta to at most 100 ms.
                const Timestep deltaTime(std::min(std::chrono::duration<f32>(time - lastFrameTime).count(), 0.1F));
                lastFrameTime = time;

                // Update each layer.
                for (const auto &layer : mApplication->mLayers) {
                    layer->OnUpdate(deltaTime);
                }
            }

            // Try to render a frame.
            switch (mRenderer->Render()) {
                case FrameResult::Rendered:
                    VE_PROFILE_END_FRAME();
                    break;
                case FrameResult::Skipped:
                    mPlatform->WaitForEvents(0.01f);
                    // This must come after the wait, because otherwise the next frame would include the waiting time.
                    VE_PROFILE_SKIP_FRAME();
                    break;
                case FrameResult::DeviceLost:
                    VFATAL("The GPU stopped responding, terminating the application.");
                    Stop(StatusCode::GraphicsDeviceLost);
                    break;
            }
        }
    }

    void Engine::onEvent(Event &event) {
        EventDispatcher dispatcher(event);

        // Do this before the layers get the event, so that no layer can keep the new size from the renderer.
        dispatcher.Dispatch<FrameBufferResizedEvent>([this](auto &e) -> bool { return onFrameBufferResized(e); });

        // The window can send events while the application is still being created.
        if (nullptr != mApplication) {
            // Propagate the event through the layers in reverse order (from top to bottom).
            for (const auto &layer : std::ranges::reverse_view(mApplication->mLayers)) {
                // If the event has been handled, stop propagating.
                if (event.Handled) {
                    break;
                }

                // Otherwise, pass the event to the layer.
                layer->OnEvent(event);
            }
        }

        // If the window closed event is dispatched, stop the engine.
        dispatcher.Dispatch<WindowClosedEvent>([this]([[maybe_unused]] auto &e) -> bool {
            Stop();
            return false;
        });
    }

    bool Engine::onFrameBufferResized(const FrameBufferResizedEvent &event) {
        // The window exists before the renderer, so an event can arrive before there is a renderer.
        if (nullptr != mRenderer) {
            mRenderer->OnFrameBufferResized(event.Extents);
        }

        return false;
    }

} // namespace Vulkyrie
