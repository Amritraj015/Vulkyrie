module;

#include "vulkyrie_macros.h"

module vulkyrie.application.application;

import std;
import vulkyrie.core.status_codes;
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
import vulkyrie.platform.events.application.window_created_event;
import vulkyrie.platform.events.application.window_resized_event;
import vulkyrie.platform.events.event;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.rhi_types;
import vulkyrie.vulkan.vulkan_renderer;

namespace Vulkyrie {

    namespace {

        WindowProps ConvertToWindowProps(const ApplicationSettings &settings) {
            return WindowProps{
                .Dimensions = settings.GraphicsSettings.WindowDimensions,
                .Title = settings.GeneralSettings.Name,
                .EnableVSync = settings.GraphicsSettings.EnableVSync,
                .GraphicsAPI = settings.GraphicsSettings.API,
            };
        }

        [[nodiscard]] Scope<Renderer> CreateRenderer(const GraphicsAPI api, const DeviceCreationInfo &info) {
            switch (api) {
                case GraphicsAPI::Vulkan:
                    return CreateVulkanRenderer(info);
                case GraphicsAPI::Direct3D:
                    return nullptr;
                default:
                    VASSERT(false, "Invalid Renderer Type");
            };

            std::unreachable();
        }

    } // namespace

    Application *Application::sInstance = nullptr;

    Application::Application(const ApplicationSettings &appSettings)
        : mAppSettings(appSettings)
        , mPlatform(CreateScope<Platform>(ConvertToWindowProps(mAppSettings), [this](Event &event) { this->OnEvent(event); }))
        , mRunning(false) {
        sInstance = this;
    }

    StatusCode Application::Run() {
        // Try to create the application window, if it fails, return the status code.
        VE_RETURN_ON_FAILURE(mPlatform->CreateWindow());

        const auto &graphicsSettings = mAppSettings.GraphicsSettings;

        VINFO("Application          | {} ({})", mAppSettings.GeneralSettings.Name, mAppSettings.GeneralSettings.Version.ToString());
        VINFO("Engine               | {} (v{})", kEngineName.Data(), kEngineVersionString.Data());
        VINFO("Window Dimensions    | {} x {}", graphicsSettings.WindowDimensions.Width, graphicsSettings.WindowDimensions.Height);
        VINFO("Enable V-Sync        | {}", graphicsSettings.EnableVSync);

        const DeviceCreationInfo info = {
            mAppSettings.GeneralSettings,
            WindowHandle{ mPlatform->GetWindowHandle(), nullptr },
            graphicsSettings,
        };

        // Try to initialzed the renderer.
        mRenderer = CreateRenderer(graphicsSettings.API, info);

        // -----------------------------------------------------------------------------------------------------------
        // TODO: Need to do a better job of all these checks. These are ugly.
        if (nullptr == mRenderer) {
            return StatusCode::UnsupportedGraphicsAPI;
        }

        // Initialize the renderer context.
        VE_RETURN_ON_FAILURE(mRenderer->InitializeContext());

        // TODO: This probably can be removed because the line above will return on context initialization failure.
        // Return an error status code if the renderer context failed to initialized.
        if (!mRenderer->ContextCreated()) {
            return StatusCode::FailedToInitializeRendererContext;
        }
        // -----------------------------------------------------------------------------------------------------------

        // Mark the application as running.
        mRunning = true;
        f32 lastFrameTime = 0.0F;

        // Raise the window created event.
        WindowCreatedEvent event(graphicsSettings.WindowDimensions);
        OnInit(event);

        // Main application loop.
        while (mRunning) {
            VLKY_PROFILE_SCOPE("MainApplicationLoop");

            {
                VLKY_PROFILE_SCOPE("ApplicationLayerProcessQueuedOperations");

                // Process any pending layer operations.
                mLayers.ProcessQueuedOperations();
            }

            {
                VLKY_PROFILE_SCOPE("ApplicationLayerUpdate");

                // Calculate the time since the last frame.
                const f32 time = mPlatform->GetTime();
                Timestep deltaTime(std::min(time - lastFrameTime, 0.1F)); // clamp MAX delta (100 ms)
                lastFrameTime = time;

                // Update each layer.
                for (const auto &layer : mLayers) {
                    layer->OnUpdate(deltaTime);
                }
            }

            {
                VLKY_PROFILE_SCOPE("ApplicationRender");

                // Render the application.
                mRenderer->Render();
            }

            {
                // TODO: May need to remove this.
                // TODO: Probably not needed for Vulkan.
                VLKY_PROFILE_SCOPE("ApplicationWindowUpdate");

                // Update the application window.
                mPlatform->OnUpdate();
            }
        }

        // Return the status code.
        return StatusCode::Successful;
    }

    void Application::OnEvent(Event &event) {
        EventDispatcher dispatcher(event);

        // Propagate the event through the layers in reverse order (from top to bottom).
        for (const auto &layer : std::ranges::reverse_view(mLayers)) {
            // If the event has been handled, stop propagating.
            if (event.Handled) {
                break;
            }

            // Else, pass the event to the layer.
            layer->OnEvent(event);
        }

        dispatcher.Dispatch<WindowResizedEvent>([this](auto &e) -> bool { return this->OnWindowResized(e); });

        // If the window closed event is dispatched, stop the application.
        dispatcher.Dispatch<WindowClosedEvent>([this]([[maybe_unused]] auto &e) -> bool {
            Stop();
            return false;
        });
    }

    bool Application::OnWindowResized(const WindowResizedEvent &event) {
        mRenderer->OnWindowResize(event.Width, event.Height);

        mAppSettings.GraphicsSettings.WindowDimensions.Height = event.Height;
        mAppSettings.GraphicsSettings.WindowDimensions.Width = event.Width;

        return false;
    }

    bool Application::OnInit([[maybe_unused]] WindowCreatedEvent &event) {
        return false;
    }

} // namespace Vulkyrie
