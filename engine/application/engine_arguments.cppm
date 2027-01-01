export module vulkyrie.application.application:internal.engine_arguments;

import std;
import vulkyrie.application.command_line_args;
import vulkyrie.core.types.application_types;

namespace Vulkyrie {

    /** @brief Takes the engine's own arguments, which every app has. They must never name a library, a program or a file, because a web page
     * can pass arguments through a link that starts the game.
     * @param settings What the application chose.
     * @param commandLineArgs The arguments to take from.
     * @returns The settings, with those replaced that were given on the command line. */
    [[nodiscard]] ApplicationSettings ApplyEngineArguments(ApplicationSettings settings, CommandLineArgs &commandLineArgs) {
        if (const std::optional<bool> validation = commandLineArgs.TakeSwitch("--validation"); validation.has_value()) {
            settings.GraphicsSettings.ValidationSettings.Enabled = *validation;
        }

        if (const std::optional<std::string_view> device = commandLineArgs.Take("--device"); device.has_value()) {
            settings.GraphicsSettings.DeviceName = *device;
        }

        if (const std::optional<bool> debugNames = commandLineArgs.TakeSwitch("--debug-names"); debugNames.has_value()) {
            settings.GraphicsSettings.EnableDebugNames = *debugNames;
        }

        return settings;
    }

} // namespace Vulkyrie
