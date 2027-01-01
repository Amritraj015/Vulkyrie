export module vulkyrie.platform.platform:internal.input.input_window;

namespace Vulkyrie {

    /** @brief Sets the window that the input functions read from. `Platform` sets it after it has created its window,
     * and clears it before it destroys the window. The input functions must not be called while there is no window.
     * @param nativeWindow The native window handle, or null to clear it.
     */
    void BindInputWindow(void *nativeWindow) noexcept;

} // namespace Vulkyrie
