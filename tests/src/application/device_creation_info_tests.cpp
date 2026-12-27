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
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;

namespace {

    [[nodiscard]] ApplicationSettings MakeSettings() {
        return ApplicationSettings{
            .GeneralSettings = { .Name = "SettingsTests", .Version = { 3, 2, 1 } },
            .GraphicsSettings = { .WindowDimensions = Extent2D{ 640, 480 } },
        };
    }

    /** @brief Sets `VULKYRIE_VALIDATION`, or removes it if given null, and puts it back afterwards. */
    class ValidationVariable final {
    public:
        explicit ValidationVariable(const char *value) {
            if (const char *old = std::getenv(kName); nullptr != old) mOld = old;
            set(value);
        }

        VE_DELETE_MOVE_AND_COPY(ValidationVariable);

        ~ValidationVariable() {
            set(mOld.has_value() ? mOld->c_str() : nullptr);
        }

    private:
        static constexpr const char *kName = "VULKYRIE_VALIDATION";

        static void set(const char *value) {
#if defined(_WIN32)
            _putenv_s(kName, nullptr == value ? "" : value);
#else
            nullptr == value ? unsetenv(kName) : setenv(kName, value, 1);
#endif
        }

        std::optional<std::string> mOld;
    };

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
    const ValidationVariable variable(nullptr);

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

TEST_CASE("MakeDeviceCreationInfo - the environment variable overrides the validation switch", "[application]") {
    ApplicationSettings settings = MakeSettings();
    settings.GraphicsSettings.ValidationSettings.Enabled = GENERATE(true, false);

    const auto [value, expected] = GENERATE(std::pair{ "1", true }, std::pair{ "0", false });
    const ValidationVariable variable(value);

    REQUIRE(MakeDeviceCreationInfo(settings, {}, Extent2D{ 640, 480 }, 1).ValidationSettings.Enabled == expected);
}
