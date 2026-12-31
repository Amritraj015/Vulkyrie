module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.application:engine;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.platform.events.application.frame_buffer_resized_event;
import vulkyrie.platform.events.event;
import vulkyrie.platform.platform;
import vulkyrie.renderer.renderer;

export namespace Vulkyrie {
    class Application;

    /** @brief Runs the program's application: owns it, the window, the renderer and the main loop.
     *
     * An engine exists only while `Run` runs, and it starts everything before it creates the application. So an application and its layers can
     * use all of it from their first constructor to their last destructor. */
    class Engine final {
    public:
        /** @brief Runs the application that `DescribeApplication` describes, until something calls `Stop`.
         *
         * Reads the arguments, opens the window, starts the renderer, creates the application and draws frames. At the end it destroys the layers,
         * the application, the renderer and the window, in this order. The job system must be running.
         * @param arguments What `main` received.
         * @returns What `Stop` was given, or why the program couldn't start. */
        [[nodiscard]] static StatusCode Run(std::span<const char *const> arguments);

        VE_DELETE_MOVE_AND_COPY(Engine);

        /** @brief Gets the engine that runs the application. Only code that `Run` calls may use it.
         * @returns A reference to the engine.
         */
        [[nodiscard]] VE_INLINE static Engine &GetSingleton() {
            VASSERT(nullptr != sInstance, "Engine::GetSingleton: there is an engine only while Engine::Run runs.");

            return *sInstance;
        }

        /** @brief Gets the native window handle.
         * @returns A pointer to the native window.
         */
        [[nodiscard]] VE_INLINE void *GetWindowHandle() const {
            return mPlatform->GetWindowHandle();
        }

        /** @brief Gets the dimensions of the window.
         * @returns The current size in screen coordinates, the units mouse positions use. On high-DPI screens it differs from the size in pixels.
         */
        [[nodiscard]] VE_INLINE Extent2D GetWindowDimensions() const {
            return mPlatform->GetWindowSize();
        }

        /** @brief Gets the current time in seconds since the engine started.
         * @returns The current time in seconds.
         */
        [[nodiscard]] VE_INLINE f32 GetTime() const {
            return mPlatform->GetTime();
        }

        /** @brief Sets whether the window captures the mouse when it is focused.
         * @param capture True to capture the mouse on focus, false to not capture.
         */
        void VE_INLINE CaptureMouseOnFocus(bool capture) const {
            mPlatform->CaptureMouseOnFocus(capture);
        }

        /** @brief Ends the program after the current frame, or before the first one if the application is still being created.
         * @param result What `Run` returns, and with it the program's exit code. If this is called more than once, the first failure counts. */
        VE_INLINE void Stop(StatusCode result = StatusCode::Successful) {
            mRunning = false;
            if (StatusCode::Successful == mResult) mResult = result;
        }

        /** @brief Turns VSync on or off from the next frame on.
         * @param enable True to wait for the display's refresh when presenting. */
        VE_INLINE void SetVSync(bool enable) noexcept {
            mRenderer->SetVSync(enable);
        }

    private:
        /** @brief The engine that runs the application, or null. */
        static Engine *sInstance;

        // In the order they start. C++ destroys them in reverse, so each may use those above it until it is gone.

        /** @brief The window. */
        Scope<Platform> mPlatform;

        /** @brief The renderer. */
        Scope<Renderer> mRenderer;

        /** @brief The application. Null while everything above it starts. */
        Scope<Application> mApplication;

        /** @brief Whether the main loop goes on. */
        bool mRunning = true;

        /** @brief What `Run` returns. */
        StatusCode mResult = StatusCode::Successful;

        /** @brief Only for `Run`. */
        Engine();

        /** @brief Destroys the layers, then the application, then the parts of the engine. */
        ~Engine();

        /** @brief Opens the window and starts the renderer.
         * @param settings What the application chose, except where the command line says otherwise.
         * @returns `Successful`, or the status code of the first step that failed. */
        [[nodiscard]] StatusCode start(const ApplicationSettings &settings);

        /** @brief Draws frames until something calls `Stop`. */
        void loop();

        /** @brief Passes an event to the layers from top to bottom, then handles it.
         * @param event The event to handle.
         */
        void onEvent(Event &event);

        /** @brief Handles framebuffer resize events.
         * @param event The framebuffer resized event.
         * @returns True if the event was handled successfully, false otherwise.
         */
        bool onFrameBufferResized(const FrameBufferResizedEvent &event);
    };

} // namespace Vulkyrie
