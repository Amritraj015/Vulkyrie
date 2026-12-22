export module vulkyrie.platform.input.inputs;

import std;
import vulkyrie.platform.events.enums.key_code;
import vulkyrie.platform.events.enums.mouse_button;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Checks if a specific key is currently pressed.
     * @param key The key code to check.
     * @returns True if the key is pressed, false otherwise.
     */
    [[nodiscard]] bool IsKeyPressed(const KeyCode key);

    /** @brief Checks if a specific mouse button is currently pressed.
     * @param button The mouse button to check.
     * @returns True if the mouse button is pressed, false otherwise.
     */
    [[nodiscard]] bool IsMouseButtonPressed(const MouseButton button);

    /** @brief Gets the current position of the mouse cursor.
     * @returns A pair of floats representing the X and Y coordinates of the mouse cursor.
     */
    [[nodiscard]] std::pair<f32, f32> GetMousePosition();

    namespace detail {

        /** @brief Sets the window the input functions poll. `Platform` binds its window once created and unbinds it
         * before destroying it; the input functions must not run while no window is bound.
         * @param nativeWindow The native window handle, or null to unbind.
         */
        void BindInputWindow(void *nativeWindow) noexcept;

    } // namespace detail

} // namespace Vulkyrie
