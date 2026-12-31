module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.application.command_line_args;

import std;
import vulkyrie.core.status_codes;

export namespace Vulkyrie {

    /** @brief The arguments the program was started with, written as `--name=value`. Whoever knows an argument takes it out: first
     * the application, then the engine. What is left is unknown or has a wrong value, and the program stops. */
    class CommandLineArgs final {
    public:
        /** @brief Reads the arguments.
         * @param arguments What `main` received. The first is the program's own name, which is left out. The text isn't copied. */
        explicit CommandLineArgs(std::span<const char *const> arguments);

        VE_DELETE_MOVE_AND_COPY(CommandLineArgs);

        /** @brief Takes an argument's value. If the argument is given more than once, the last one counts.
         *
         * **The value can be anything,** and it can come from a stranger, such as a web page with a link that starts the game. Check it
         * before using it as a path, a number or a size.
         * @param name The argument's name with its dashes, such as `--level`.
         * @returns The value, which stays valid until the program ends, or nothing if the argument is missing or has no value. */
        [[nodiscard]] std::optional<std::string_view> Take(std::string_view name);

        /** @brief Takes an argument that is `on` or `off`. If it is given more than once, the last one counts.
         * @param name The argument's name with its dashes, such as `--validation`.
         * @returns True for `on`, false for `off`, or nothing if the argument is missing or has another value. */
        [[nodiscard]] std::optional<bool> TakeSwitch(std::string_view name);

        /** @brief Logs every argument that nobody has taken.
         * @returns `Successful` if there is none, or `InvalidCommandLineArgs`. */
        [[nodiscard]] StatusCode CheckAllTaken() const;

    private:
        /** @brief The arguments that nobody has taken yet. */
        std::vector<std::string_view> mArguments;

        /** @brief Takes every `name=value` whose value is accepted. The others stay, so that `CheckAllTaken` reports them.
         * @param name The argument's name with its dashes.
         * @param accepts Whether a value is right.
         * @returns The last accepted value, or nothing. */
        [[nodiscard]] std::optional<std::string_view> takeAccepted(std::string_view name, bool (*accepts)(std::string_view value));
    };

} // namespace Vulkyrie
