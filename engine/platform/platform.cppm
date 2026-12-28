module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.platform.platform;

import std;
import vulkyrie.core.types.application_types;
import vulkyrie.core.status_codes;
import vulkyrie.platform.events.event;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

export import :input.inputs;

// Private: nothing in these is exported.
export import :internal.input.input_window;

export namespace Vulkyrie {

    using EventCallbackFn = std::function<void(Event &)>;

    class Platform final {
    public:
        VE_DELETE_MOVE_AND_COPY(Platform);

        /** @brief Constructs a new Window with the given properties.
         * @param windowProps The properties for the window.
         * @param eventCallbackFn The callback function for handling events.
         */
        Platform(const WindowProps &windowProps, const EventCallbackFn &eventCallbackFn) noexcept;

        /** @brief Default constructor for the Window class. */
        ~Platform();

        /** @brief Gets the native window handle.
         * @returns A pointer to the native window.
         */
        [[nodiscard]] VE_INLINE void *GetWindowHandle() const {
            return pWindow;
        }

        /** @brief Creates a new window for the application.
         * @returns StatusCode indicating success or failure.
         * */
        [[nodiscard]] StatusCode CreateWindow();

        /** @brief Polls for pending events. */
        void PollEvents() const;

        /** @brief Waits for events.
         * @param timeoutSeconds timeout in seconds to wait for.
         */
        void WaitForEvents(f32 timeoutSeconds);

        /** @brief Gets the size of the window.
         * @returns The size in screen coordinates, or the requested size before `CreateWindow`.
         */
        [[nodiscard]] Extent2D GetWindowSize() const;

        /** @brief Gets the size of the current frame buffer.
         * @returns The size of the current frame buffer represented as `Extend2D`.
         */
        [[nodiscard]] Extent2D GetFrameBufferSize() const;

        /** @brief Gets the current time in seconds since the window was created.
         * @returns The current time in seconds.
         */
        [[nodiscard]] f32 GetTime() const;

        /** @brief Captures or releases the mouse cursor when the window gains or loses focus.
         * @param enable True to capture the mouse on focus, false to release it.
         */
        void CaptureMouseOnFocus(bool enable);

        /** @brief Gets the folder that holds the running program, wherever it was started from. Asks the OS only once.
         * @returns The folder, or an empty path if the OS can't say.
         */
        [[nodiscard]] static const std::filesystem::path &GetExecutableDirectory();

    protected:
        /** Handle for the window. */
        void *pWindow;

        /** @brief The properties of the window. */
        WindowProps mWindowProps;

        /** @brief The event callback function for handling events. */
        EventCallbackFn mEventCallbackFn;
    };

} // namespace Vulkyrie
