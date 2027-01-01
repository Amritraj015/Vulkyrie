module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.command_line_args;

import std;
import vulkyrie.core.status_codes;

export namespace Vulkyrie {

    /** @brief The arguments that the program was started with, written as `--name=value`. The application takes the
     * arguments that it knows first, and the engine takes its own after that. If any argument is left, it is unknown or
     * has an invalid value, and the program stops. */
    class CommandLineArgs final {
    public:
        /** @brief Reads the arguments.
         * @param arguments The arguments that `main` received. The first one is the name of the program and is left
         * out. The text isn't copied. */
        explicit CommandLineArgs(std::span<const char *const> arguments);

        VE_DELETE_MOVE_AND_COPY(CommandLineArgs);

        /** @brief Takes the value of an argument. If the argument was given more than once, the last one counts.
         *
         * **The value can be anything,** and it may come from a stranger, such as a web page with a link that starts
         * the game. Check it before you use it as a path, a number or a size.
         * @param name The name of the argument with its dashes, such as `--level`.
         * @returns The value, which stays valid until the program ends. It is empty if the argument is missing or has
         * no value. */
        [[nodiscard]] std::optional<std::string_view> Take(std::string_view name);

        /** @brief Takes an argument that is `on` or `off`. If it was given more than once, the last one counts.
         * @param name The name of the argument with its dashes, such as `--validation`.
         * @returns True for `on` and false for `off`. It is empty if the argument is missing or has another value. */
        [[nodiscard]] std::optional<bool> TakeSwitch(std::string_view name);

        /** @brief Logs every argument that nobody has taken.
         * @returns `Successful` if there is none, or `InvalidCommandLineArgs`. */
        [[nodiscard]] StatusCode CheckAllTaken() const;

    private:
        /** @brief The arguments that haven't been taken yet. */
        std::vector<std::string_view> mArguments;

        /** @brief Takes every argument with this name whose value is accepted. The others stay in the list, so that
         * `CheckAllTaken` reports them.
         * @param name The name of the argument with its dashes.
         * @param accepts Returns whether a value is valid.
         * @returns The last accepted value. It is empty if there is none. */
        [[nodiscard]] std::optional<std::string_view> takeAccepted(std::string_view name, bool (*accepts)(std::string_view value));
    };

} // namespace Vulkyrie
