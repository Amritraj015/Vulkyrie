export module vulkyrie.application.application:internal.engine_arguments;

import std;
import vulkyrie.application.command_line_args;
import vulkyrie.core.types.application_types;

namespace Vulkyrie {

    /** @brief Applies the engine's own command line arguments, which every app has. They must never name a library, a
     * program or a file, because a web page can pass arguments through a link that starts the game.
     * @param settings The settings that the application chose.
     * @param commandLineArgs The arguments. The engine's own ones are taken out.
     * @returns The settings, in which the values from the command line replace the application's. */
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
