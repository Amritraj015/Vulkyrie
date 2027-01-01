module;

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.application.application;

import std;
import vulkyrie.application.command_line_args;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.application_types;

using namespace Vulkyrie;

TEST_CASE("ApplyEngineArguments - keeps the application's settings without arguments", "[application][commandline]") {
    ApplicationSettings settings{};
    settings.GeneralSettings.Name = "Test";
    settings.GraphicsSettings.ValidationSettings.Enabled = GENERATE(true, false);
    settings.GraphicsSettings.DeviceName = "radeon";

    CommandLineArgs commandLineArgs({});
    const ApplicationSettings applied = ApplyEngineArguments(settings, commandLineArgs);

    REQUIRE(applied.GeneralSettings.Name == "Test");
    REQUIRE(applied.GraphicsSettings.ValidationSettings.Enabled == settings.GraphicsSettings.ValidationSettings.Enabled);
    REQUIRE(applied.GraphicsSettings.DeviceName == "radeon");
}

TEST_CASE("ApplyEngineArguments - turns validation on and off, whatever the application chose", "[application][commandline]") {
    const auto [argument, expected] = GENERATE(std::pair{ "--validation=on", true }, std::pair{ "--validation=off", false });

    ApplicationSettings settings{};
    settings.GraphicsSettings.ValidationSettings.Enabled = GENERATE(true, false);
    settings.GraphicsSettings.DeviceName = "radeon";

    const std::array<const char *, 2> arguments{ "./sandbox", argument };
    CommandLineArgs commandLineArgs(arguments);
    const ApplicationSettings applied = ApplyEngineArguments(settings, commandLineArgs);

    REQUIRE(applied.GraphicsSettings.ValidationSettings.Enabled == expected);
    REQUIRE(applied.GraphicsSettings.DeviceName == "radeon");
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("ApplyEngineArguments - turns debug names on and off, and only them", "[application][commandline]") {
    const auto [argument, expected] = GENERATE(std::pair{ "--debug-names=on", true }, std::pair{ "--debug-names=off", false });

    ApplicationSettings settings{};
    settings.GraphicsSettings.EnableDebugNames = GENERATE(true, false);
    settings.GraphicsSettings.ValidationSettings.Enabled = GENERATE(true, false);

    const std::array<const char *, 2> arguments{ "./sandbox", argument };
    CommandLineArgs commandLineArgs(arguments);
    const ApplicationSettings applied = ApplyEngineArguments(settings, commandLineArgs);

    REQUIRE(applied.GraphicsSettings.EnableDebugNames == expected);
    REQUIRE(applied.GraphicsSettings.ValidationSettings.Enabled == settings.GraphicsSettings.ValidationSettings.Enabled);
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("ApplyEngineArguments - chooses the GPU by part of its name", "[application][commandline]") {
    ApplicationSettings settings{};
    settings.GraphicsSettings.DeviceName = "radeon";

    const std::array<const char *, 2> arguments{ "./sandbox", "--device=llvmpipe" };
    CommandLineArgs commandLineArgs(arguments);
    const ApplicationSettings applied = ApplyEngineArguments(settings, commandLineArgs);

    REQUIRE(applied.GraphicsSettings.DeviceName == "llvmpipe");
    REQUIRE(applied.GraphicsSettings.ValidationSettings.Enabled == settings.GraphicsSettings.ValidationSettings.Enabled);
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("ApplyEngineArguments - leaves the application's own arguments and wrong values", "[application][commandline]") {
    ApplicationSettings settings{};
    settings.GraphicsSettings.ValidationSettings.Enabled = GENERATE(true, false);
    settings.GraphicsSettings.DeviceName = "radeon";

    const char *argument = GENERATE("--level=town", "--validation=1", "--validation", "--debug-names=1", "--device=", "--device");
    CAPTURE(argument);

    const std::array<const char *, 2> arguments{ "./sandbox", argument };
    CommandLineArgs commandLineArgs(arguments);
    const ApplicationSettings applied = ApplyEngineArguments(settings, commandLineArgs);

    REQUIRE(applied.GraphicsSettings.ValidationSettings.Enabled == settings.GraphicsSettings.ValidationSettings.Enabled);
    REQUIRE(applied.GraphicsSettings.DeviceName == "radeon");
    REQUIRE(StatusCode::InvalidCommandLineArgs == commandLineArgs.CheckAllTaken());
}
