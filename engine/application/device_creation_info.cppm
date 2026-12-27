export module vulkyrie.application.application:internal.device_creation_info;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.device_creation_info;

namespace Vulkyrie {

    /** @brief Builds what the renderer needs to start from the application's settings.
     * @param settings The application's settings. `WindowDimensions` is ignored: it is the requested size, which differs from the
     * framebuffer's on high-DPI screens.
     * @param window The window to draw into.
     * @param framebufferSize The window's size in pixels.
     * @param workerCount How many threads may record commands, including the main thread.
     * @returns The creation info, with default resource limits. The `VULKYRIE_VALIDATION` environment variable, if set, decides
     * whether validation is on.
     */
    [[nodiscard]] DeviceCreationInfo
    MakeDeviceCreationInfo(const ApplicationSettings &settings, WindowHandle window, Extent2D framebufferSize, u32 workerCount) {
        DeviceCreationInfo info{
            .ApplicationInfo = settings.GeneralSettings,
            .WindowHandle = window,
            .FramebufferSize = framebufferSize,
            .WorkerCount = workerCount,
            .EnableVSync = settings.GraphicsSettings.EnableVSync,
            .ValidationSettings = settings.GraphicsSettings.ValidationSettings,
        };

        if (const char *validation = std::getenv("VULKYRIE_VALIDATION"); nullptr != validation) {
            info.ValidationSettings.Enabled = std::string_view{ validation } == "1";
        }

        return info;
    }

} // namespace Vulkyrie
