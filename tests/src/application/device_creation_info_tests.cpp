module;

#include "vulkyrie_macros.hpp"

#include <cstdlib>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.application.application;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.platform.platform;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] ApplicationSettings MakeSettings() {
        return ApplicationSettings{
            .GeneralSettings = { .Name = "SettingsTests", .Version = { 3, 2, 1 } },
            .GraphicsSettings = { .WindowDimensions = Extent2D{ 640, 480 } },
        };
    }

    /** @brief Sets an environment variable, or removes it if the value is null. The destructor restores the old value.
     */
    class EnvironmentVariable final {
    public:
        EnvironmentVariable(const char *name, const char *value)
            : mName(name) {
            if (const char *old = std::getenv(mName); nullptr != old) mOld = old;
            set(value);
        }

        VE_DELETE_MOVE_AND_COPY(EnvironmentVariable);

        ~EnvironmentVariable() {
            set(mOld.has_value() ? mOld->c_str() : nullptr);
        }

    private:
        void set(const char *value) const {
#if defined(_WIN32)
            _putenv_s(mName, nullptr == value ? "" : value);
#else
            nullptr == value ? unsetenv(mName) : setenv(mName, value, 1);
#endif
        }

        const char *mName;
        std::optional<std::string> mOld;
    };

    /** @brief Returns the cache folder that is passed to the renderer. */
    [[nodiscard]] std::filesystem::path cacheDirectoryFor(const ApplicationSettings &settings) {
        return MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).Directories.Cache;
    }

    /** @brief Returns the shader folder that is passed to the renderer. */
    [[nodiscard]] std::filesystem::path shaderDirectoryFor(const ApplicationSettings &settings) {
        return MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).Directories.Shaders;
    }

} // namespace

TEST_CASE("MakeDeviceCreationInfo - passes VSync on", "[application]") {
    const bool enableVSync = GENERATE(true, false);

    ApplicationSettings settings = MakeSettings();
    settings.GraphicsSettings.EnableVSync = enableVSync;

    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).EnableVSync == enableVSync);
}

TEST_CASE("MakeDeviceCreationInfo - passes the worker count on", "[application]") {
    const u32 workerCount = GENERATE(1U, 4U, 16U);

    REQUIRE(MakeDeviceCreationInfo(MakeSettings(), {}, Extent2D{ 640, 480 }, workerCount).WorkerCount == workerCount);
}

TEST_CASE("MakeDeviceCreationInfo - takes its size from the framebuffer, not the requested window size", "[application]") {
    const DeviceCreationInfo info = MakeDeviceCreationInfo(MakeSettings(), {}, Extent2D{ 1280, 960 }, 1);

    REQUIRE(info.FramebufferSize.Width == 1280);
    REQUIRE(info.FramebufferSize.Height == 960);
}

TEST_CASE("MakeDeviceCreationInfo - passes the window, application info and validation features on", "[application]") {
    i32 window = 0;
    i32 display = 0;

    ApplicationSettings settings = MakeSettings();
    settings.GraphicsSettings.ValidationSettings.Features = { "sync" };

    const DeviceCreationInfo info = MakeDeviceCreationInfo(settings, { &window, &display }, Extent2D{ 640, 480 }, 1);

    REQUIRE(info.WindowHandle.NativeWindow == &window);
    REQUIRE(info.WindowHandle.NativeDisplay == &display);
    REQUIRE(std::string_view{ info.ApplicationInfo.Name.Data() } == "SettingsTests");
    REQUIRE(info.ApplicationInfo.Version.ToString() == "v3.2.1");
    REQUIRE(info.ValidationSettings.Features == std::unordered_set<std::string>{ "sync" });
}

TEST_CASE("MakeDeviceCreationInfo - passes the validation switch on", "[application]") {
    const bool enabled = GENERATE(true, false);

    ApplicationSettings settings = MakeSettings();
    settings.GraphicsSettings.ValidationSettings.Enabled = enabled;

    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).ValidationSettings.Enabled == enabled);
}

TEST_CASE("ValidationSettings - on by default in Debug builds only", "[application]") {
#if defined(VE_DEBUG)
    REQUIRE(ValidationSettings{}.Enabled);
#else
    REQUIRE_FALSE(ValidationSettings{}.Enabled);
#endif
}

TEST_CASE("MakeDeviceCreationInfo - passes the GPU's name on", "[application]") {
    ApplicationSettings settings = MakeSettings();
    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).DeviceName.empty());

    settings.GraphicsSettings.DeviceName = "llvmpipe";
    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).DeviceName == "llvmpipe");
}

TEST_CASE("MakeDeviceCreationInfo - passes the switch for debug names on", "[application]") {
    const bool enabled = GENERATE(true, false);

    ApplicationSettings settings = MakeSettings();
    settings.GraphicsSettings.EnableDebugNames = enabled;

    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).EnableDebugNames == enabled);
}

TEST_CASE("GraphicsSettings - debug names are on by default in Debug builds only", "[application]") {
#if defined(VE_DEBUG)
    REQUIRE(GraphicsSettings{}.EnableDebugNames);
#else
    REQUIRE_FALSE(GraphicsSettings{}.EnableDebugNames);
#endif
}

TEST_CASE("MakeDeviceCreationInfo - keeps the application's own cache folder", "[application]") {
    ApplicationSettings settings = MakeSettings();
    settings.DirectorySettings.CacheDirectory = "somewhere/else";

    REQUIRE(cacheDirectoryFor(settings) == std::filesystem::path{ "somewhere/else" });
}

TEST_CASE("MakeDeviceCreationInfo - an application can turn the cache off with an empty folder", "[application]") {
    ApplicationSettings settings = MakeSettings();
    settings.DirectorySettings.CacheDirectory = std::filesystem::path{};

    REQUIRE(cacheDirectoryFor(settings).empty());
}

TEST_CASE("MakeDeviceCreationInfo - looks for shaders beside the executable, whatever the working directory is", "[application]") {
    REQUIRE(shaderDirectoryFor(MakeSettings()) == Platform::GetExecutableDirectory() / "assets" / "shaders");
    REQUIRE(shaderDirectoryFor(MakeSettings()).is_absolute());
}

TEST_CASE("MakeDeviceCreationInfo - keeps the application's own shader folder, and its cache folder doesn't change", "[application]") {
    ApplicationSettings settings = MakeSettings();
    settings.DirectorySettings.ShaderDirectory = "my/shaders";

    REQUIRE(shaderDirectoryFor(settings) == std::filesystem::path{ "my/shaders" });
    REQUIRE(cacheDirectoryFor(settings) == cacheDirectoryFor(MakeSettings()));
}

#if defined(VE_DEBUG)

TEST_CASE("MakeDeviceCreationInfo - a Debug build caches beside the executable, whatever the user's folders are", "[application]") {
    const EnvironmentVariable cacheHome("XDG_CACHE_HOME", "/user/cache");
    const EnvironmentVariable home("HOME", "/home/user");
    const EnvironmentVariable localAppData("LOCALAPPDATA", "C:\\Users\\user\\AppData\\Local");

    REQUIRE(cacheDirectoryFor(MakeSettings()) == Platform::GetExecutableDirectory() / ".cache");
}

#elif defined(VE_PLATFORM_LINUX)

TEST_CASE("MakeDeviceCreationInfo - a Release build caches in the application's folder in XDG_CACHE_HOME", "[application]") {
    const EnvironmentVariable cacheHome("XDG_CACHE_HOME", "/user/cache");
    const EnvironmentVariable home("HOME", "/home/user");

    REQUIRE(cacheDirectoryFor(MakeSettings()) == std::filesystem::path{ "/user/cache/vulkyrie/SettingsTests" });
}

// According to the XDG specification, an empty XDG_CACHE_HOME counts as not set, and a relative one must be ignored.
TEST_CASE("MakeDeviceCreationInfo - a Release build caches in ~/.cache without a usable XDG_CACHE_HOME", "[application]") {
    const EnvironmentVariable cacheHome("XDG_CACHE_HOME", GENERATE(as<const char *>{}, nullptr, "", "relative/cache"));
    const EnvironmentVariable home("HOME", "/home/user");

    REQUIRE(cacheDirectoryFor(MakeSettings()) == std::filesystem::path{ "/home/user/.cache/vulkyrie/SettingsTests" });
}

TEST_CASE("MakeDeviceCreationInfo - a Release build caches beside the executable if the user has no folders", "[application]") {
    const EnvironmentVariable cacheHome("XDG_CACHE_HOME", nullptr);
    const EnvironmentVariable home("HOME", GENERATE(as<const char *>{}, nullptr, "", "relative/home"));

    REQUIRE(cacheDirectoryFor(MakeSettings()) == Platform::GetExecutableDirectory() / ".cache");
}

#endif
