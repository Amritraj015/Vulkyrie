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

    /** @brief Runs the program's application. It owns the application, the window, the renderer and the main loop.
     *
     * An engine only exists while `Run` is running, and it starts everything else before it creates the application. An
     * application and its layers can therefore use all of it from their first constructor to their last destructor. */
    class Engine final {
    public:
        /** @brief Runs the application that `DescribeApplication` describes, until `Stop` is called.
         *
         * It reads the arguments, opens the window, starts the renderer, creates the application and draws frames. At
         * the end, it destroys the layers, the application, the renderer and the window, in this order. The job system
         * must already be running.
         * @param arguments The arguments that `main` received.
         * @returns The result that was passed to `Stop`, or the reason why the program couldn't start. */
        [[nodiscard]] static StatusCode Run(std::span<const char *const> arguments);

        VE_DELETE_MOVE_AND_COPY(Engine);

        /** @brief Gets the engine that runs the application. This may only be called while `Run` is running.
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
         * @returns The current size in screen coordinates, which mouse positions use too. On high-DPI screens, it
         * differs from the size in pixels.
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

        /** @brief Ends the program after the current frame. If the application is still being created, it ends before
         * the first frame.
         * @param result The value that `Run` returns, which also becomes the exit code of the program. If this is
         * called more than once, the first failure counts. */
        VE_INLINE void Stop(StatusCode result = StatusCode::Successful) {
            mRunning = false;
            if (StatusCode::Successful == mResult) mResult = result;
        }

        /** @brief Turns VSync on or off, starting with the next frame.
         * @param enable True to wait for the refresh of the display when presenting. */
        VE_INLINE void SetVSync(bool enable) noexcept {
            mRenderer->SetVSync(enable);
        }

    private:
        /** @brief The engine that runs the application. It is null if there is none. */
        static Engine *sInstance;

        // The members are in the order in which they start. C++ destroys them in reverse order, so each one can use
        // those above it until it is destroyed.

        /** @brief The window. */
        Scope<Platform> mPlatform;

        /** @brief The renderer. */
        Scope<Renderer> mRenderer;

        /** @brief The application. It is null while everything above it starts. */
        Scope<Application> mApplication;

        /** @brief Whether the main loop continues. */
        bool mRunning = true;

        /** @brief The value that `Run` returns. */
        StatusCode mResult = StatusCode::Successful;

        /** @brief Only `Run` creates an engine. */
        Engine();

        /** @brief Destroys the layers, then the application, and then the other parts of the engine. */
        ~Engine();

        /** @brief Opens the window and starts the renderer.
         * @param settings The application's settings, after the command line arguments have been applied.
         * @returns `Successful`, or the status code of the first step that failed. */
        [[nodiscard]] StatusCode start(const ApplicationSettings &settings);

        /** @brief Draws frames until `Stop` is called. */
        void loop();

        /** @brief Passes an event to the layers from top to bottom, and then handles it.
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
