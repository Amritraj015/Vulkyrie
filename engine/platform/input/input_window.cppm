export module vulkyrie.platform.platform:internal.input.input_window;

namespace Vulkyrie {

    /** @brief Sets the window the input functions poll. `Platform` binds its window once created and unbinds it
     * before destroying it; the input functions must not run while no window is bound.
     * @param nativeWindow The native window handle, or null to unbind.
     */
    void BindInputWindow(void *nativeWindow) noexcept;

} // namespace Vulkyrie
