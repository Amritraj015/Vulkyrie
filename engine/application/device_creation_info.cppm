module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.application:internal.device_creation_info;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.platform.platform;
import vulkyrie.rhi.device_creation_info;

namespace Vulkyrie {

    /** @brief Creates the renderer's creation info from the application's settings, with default resource limits.
     *
     * If the settings name no cache folder, a Debug build uses `.cache/` beside the executable, and a Release build
     * uses the application's own folder in the user's cache folder. If they name no shader folder, `assets/shaders/`
     * beside the executable is used.
     * @param settings The application's settings. `WindowDimensions` is ignored, because it is the requested size,
     * which differs from the size of the framebuffer on high-DPI screens.
     * @param window The window to draw into.
     * @param framebufferSize The size of the window in pixels.
     * @param workerCount The number of threads that may record commands, including the main thread.
     * @returns The creation info.
     */
    [[nodiscard]] DeviceCreationInfo
    MakeDeviceCreationInfo(const ApplicationSettings &settings, WindowHandle window, Extent2D framebufferSize, u32 workerCount) {
        DeviceDirectories directories{
            .Cache = settings.DirectorySettings.CacheDirectory.value_or(std::filesystem::path{}),
            .Shaders = settings.DirectorySettings.ShaderDirectory.value_or(Platform::GetExecutableDirectory() / "assets" / "shaders"),
        };

        if (!settings.DirectorySettings.CacheDirectory.has_value()) {
            // This is always empty in a Debug build, which keeps its files beside the executable.
            std::filesystem::path userCacheDirectory{};

#if !defined(VE_DEBUG) && defined(VE_PLATFORM_LINUX)
            if (const char *cacheHome = std::getenv("XDG_CACHE_HOME"); nullptr != cacheHome && std::filesystem::path(cacheHome).is_absolute()) {
                userCacheDirectory = cacheHome;
            } else if (const char *home = std::getenv("HOME"); nullptr != home && std::filesystem::path(home).is_absolute()) {
                userCacheDirectory = std::filesystem::path(home) / ".cache";
            }
#elif !defined(VE_DEBUG) && defined(VE_PLATFORM_WINDOWS)
            if (const char *localAppData = std::getenv("LOCALAPPDATA"); nullptr != localAppData && std::filesystem::path(localAppData).is_absolute()) {
                userCacheDirectory = localAppData;
            }
#endif

            if (!userCacheDirectory.empty()) {
                directories.Cache = userCacheDirectory / "vulkyrie" / settings.GeneralSettings.Name.Data();
            } else if (const std::filesystem::path &executableDirectory = Platform::GetExecutableDirectory(); !executableDirectory.empty()) {
                directories.Cache = executableDirectory / ".cache";
            }
        }

        return DeviceCreationInfo{
            .ApplicationInfo = settings.GeneralSettings,
            .WindowHandle = window,
            .DeviceName = settings.GraphicsSettings.DeviceName,
            .Directories = directories,
            .FramebufferSize = framebufferSize,
            .WorkerCount = workerCount,
            .EnableVSync = settings.GraphicsSettings.EnableVSync,
            .ValidationSettings = settings.GraphicsSettings.ValidationSettings,
            .EnableDebugNames = settings.GraphicsSettings.EnableDebugNames,
        };
    }

} // namespace Vulkyrie
