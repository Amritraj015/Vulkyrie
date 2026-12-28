module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.application:internal.device_creation_info;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.platform.platform;
import vulkyrie.rhi.device_creation_info;

namespace Vulkyrie {

    /** @brief Builds what the renderer needs to start from the application's settings.
     * @param settings The application's settings. `WindowDimensions` is ignored: it is the requested size, which differs from the
     * framebuffer's on high-DPI screens.
     * @param window The window to draw into.
     * @param framebufferSize The window's size in pixels.
     * @param workerCount How many threads may record commands, including the main thread.
     * @returns The creation info, with default resource limits. The `VULKYRIE_VALIDATION` environment variable, if set, decides
     * whether validation is on. If the settings name no cache folder, it is `.cache/` beside the executable in a Debug build, and the
     * application's own folder in the user's cache folder in a Release build.
     */
    [[nodiscard]] DeviceCreationInfo
    MakeDeviceCreationInfo(const ApplicationSettings &settings, WindowHandle window, Extent2D framebufferSize, u32 workerCount) {
        DirectorySettings directorySettings = settings.DirectorySettings;

        if (!directorySettings.CacheDirectory.has_value()) {
            // Always empty in a Debug build, which keeps its files beside the executable.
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
                directorySettings.CacheDirectory = userCacheDirectory / "vulkyrie" / settings.GeneralSettings.Name.Data();
            } else if (const std::filesystem::path &executableDirectory = Platform::GetExecutableDirectory(); !executableDirectory.empty()) {
                directorySettings.CacheDirectory = executableDirectory / ".cache";
            }
        }

        DeviceCreationInfo info{
            .ApplicationInfo = settings.GeneralSettings,
            .WindowHandle = window,
            .DirectorySettings = directorySettings,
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
