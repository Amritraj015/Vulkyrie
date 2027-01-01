module;

#include "vulkyrie_macros.hpp"

module vulkyrie.application.command_line_args;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;

namespace Vulkyrie {

    CommandLineArgs::CommandLineArgs(std::span<const char *const> arguments)
        : mArguments(std::from_range, arguments | std::views::drop(1)) {
    }

    std::optional<std::string_view> CommandLineArgs::Take(std::string_view name) {
        return takeAccepted(name, [](std::string_view value) { return !value.empty(); });
    }

    std::optional<bool> CommandLineArgs::TakeSwitch(std::string_view name) {
        return takeAccepted(name, [](std::string_view value) { return "on" == value || "off" == value; }).transform([](std::string_view value) {
            return "on" == value;
        });
    }

    StatusCode CommandLineArgs::CheckAllTaken() const {
        for (const std::string_view argument : mArguments) {
            // `{:?}` escapes control characters. Otherwise, an argument could clear the terminal or write fake lines
            // into the log.
            VERROR("The argument {:?} is unknown, or its value is wrong.", argument);
        }

        return mArguments.empty() ? StatusCode::Successful : StatusCode::InvalidCommandLineArgs;
    }

    std::optional<std::string_view> CommandLineArgs::takeAccepted(std::string_view name, bool (*accepts)(std::string_view value)) {
        const auto matches = [name, accepts](std::string_view argument) {
            const usize equals = argument.find('=');

            return std::string_view::npos != equals && argument.substr(0, equals) == name && accepts(argument.substr(equals + 1));
        };

        const auto last = std::ranges::find_last_if(mArguments, matches);

        if (last.empty()) return std::nullopt;

        const std::string_view value = last.front().substr(name.size() + 1);
        std::erase_if(mArguments, matches);

        return value;
    }

} // namespace Vulkyrie
