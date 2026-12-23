export module vulkyrie.application.application:internal.device_creation_info;

import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.rhi_types;

namespace Vulkyrie {

    /** @brief Builds what the renderer needs to start from the application's settings.
     * @param settings The application's settings. `WindowDimensions` is ignored: it is the requested size, which differs from the
     * framebuffer's on high-DPI screens.
     * @param window The window to draw into.
     * @param framebufferSize The window's size in pixels.
     * @param workerCount How many threads may record commands, including the main thread.
     * @returns The creation info, with default resource limits.
     */
    [[nodiscard]] DeviceCreationInfo
    MakeDeviceCreationInfo(const ApplicationSettings &settings, WindowHandle window, Extent2D framebufferSize, u32 workerCount) {
        return DeviceCreationInfo{
            .ApplicationInfo = settings.GeneralSettings,
            .WindowHandle = window,
            .FramebufferSize = framebufferSize,
            .WorkerCount = workerCount,
            .EnableVSync = settings.GraphicsSettings.EnableVSync,
            .ValidationSettings = settings.GraphicsSettings.ValidationSettings,
        };
    }

} // namespace Vulkyrie
