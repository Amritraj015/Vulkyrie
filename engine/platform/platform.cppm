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

// These modules are private. Nothing in them is exported.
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
         * @param timeoutSeconds The maximum time to wait, in seconds.
         */
        void WaitForEvents(f32 timeoutSeconds);

        /** @brief Gets the size of the window.
         * @returns The size in screen coordinates. Before `CreateWindow`, this is the requested size.
         */
        [[nodiscard]] Extent2D GetWindowSize() const;

        /** @brief Gets the size of the current frame buffer.
         * @returns The size of the current frame buffer in pixels.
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

        /** @brief Gets the folder that contains the running program, no matter where it was started from. It only asks
         * the operating system once.
         * @returns The folder, or an empty path if the operating system can't provide it.
         */
        [[nodiscard]] static const std::filesystem::path &GetExecutableDirectory();

    protected:
        /** @brief The native handle of the window. */
        void *pWindow;

        /** @brief The properties of the window. */
        WindowProps mWindowProps;

        /** @brief The event callback function for handling events. */
        EventCallbackFn mEventCallbackFn;
    };

} // namespace Vulkyrie
