#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

import std;
import vulkyrie;
import tests.core.temporary_directory;

using namespace Vulkyrie;
using Vulkyrie::Tests::TemporaryDirectory;

namespace {

    /** @brief Returns the arguments as `main` would receive them, with the name of the program first.
     * @param arguments The arguments. The result points to their text, so they must outlive it. */
    [[nodiscard]] std::vector<const char *> started(std::initializer_list<const char *> arguments) {
        std::vector<const char *> all{ "./sandbox" };
        all.append_range(arguments);

        return all;
    }

    /** @brief Calls `CheckAllTaken` and returns everything that it logged.
     * @param commandLineArgs The arguments.
     * @param expected The status that the call must return. */
    [[nodiscard]] std::string logOfCheck(const CommandLineArgs &commandLineArgs, StatusCode expected) {
        const TemporaryDirectory folder;
        const std::filesystem::path oldFolder = std::filesystem::current_path();

        // The logger writes into the current folder, so change that first. Nothing may throw until the folder and the
        // logger are restored.
        std::filesystem::current_path(folder.Path());
        const StatusCode opened = Logger::InitializeLogger(LoggerType::File);
        const StatusCode status = commandLineArgs.CheckAllTaken();

        // Replacing the logger closes the file, which also writes the text that is still buffered.
        const StatusCode closed = Logger::InitializeLogger(LoggerType::Console);
        std::filesystem::current_path(oldFolder);

        REQUIRE(StatusCode::Successful == opened);
        REQUIRE(StatusCode::Successful == closed);
        REQUIRE(expected == status);

        std::ifstream file{ folder.Path() / "vulkyrie_log.txt", std::ios::binary };
        REQUIRE(file.is_open());

        return { std::istreambuf_iterator<char>{ file }, {} };
    }

} // namespace

TEST_CASE("CommandLineArgs - has nothing without arguments", "[application][commandline]") {
    // Some systems can start a program without any arguments, not even the name of the program.
    const std::vector<const char *> arguments = GENERATE(std::vector<const char *>{}, std::vector<const char *>{ "./sandbox" });

    CommandLineArgs commandLineArgs(arguments);

    REQUIRE_FALSE(commandLineArgs.Take("--level").has_value());
    REQUIRE_FALSE(commandLineArgs.TakeSwitch("--validation").has_value());
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - doesn't take the program's own name for an argument", "[application][commandline]") {
    const std::array<const char *, 1> arguments{ "--level=town" };
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE_FALSE(commandLineArgs.Take("--level").has_value());
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - an argument can be taken once", "[application][commandline]") {
    const std::vector<const char *> arguments = started({ "--level=town", "--validation=on" });
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE(StatusCode::InvalidCommandLineArgs == commandLineArgs.CheckAllTaken());

    REQUIRE(commandLineArgs.Take("--level") == "town");
    REQUIRE_FALSE(commandLineArgs.Take("--level").has_value());
    REQUIRE(StatusCode::InvalidCommandLineArgs == commandLineArgs.CheckAllTaken());

    REQUIRE(commandLineArgs.TakeSwitch("--validation") == true);
    REQUIRE_FALSE(commandLineArgs.TakeSwitch("--validation").has_value());
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - returns a value unchanged", "[application][commandline]") {
    // The cases contain a value with equals signs, a value that looks like another argument, a path that leaves the
    // folder, braces, control characters and invalid UTF-8.
    const auto [argument, expected] = GENERATE(std::pair{ "--level=town", "town" },
                                               std::pair{ "--level==", "=" },
                                               std::pair{ "--level=a=b=c", "a=b=c" },
                                               std::pair{ "--level= ", " " },
                                               std::pair{ "--level=--level=x", "--level=x" },
                                               std::pair{ "--level=../../secret", "../../secret" },
                                               std::pair{ "--level={} {0} %s %n", "{} {0} %s %n" },
                                               std::pair{ "--level=\x1b[2J\n\t", "\x1b[2J\n\t" },
                                               std::pair{ "--level=\xff\xc3", "\xff\xc3" });

    const std::vector<const char *> arguments = started({ argument });
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE(commandLineArgs.Take("--level") == expected);
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - leaves an argument that isn't exactly the one asked for", "[application][commandline]") {
    const char *argument = GENERATE("--level",
                                    "--level=",
                                    "--levels=town",
                                    "--leve=town",
                                    "--LEVEL=town",
                                    "-level=town",
                                    "level=town",
                                    " --level=town",
                                    "--level =town",
                                    "town",
                                    "--",
                                    "-",
                                    "=",
                                    "=town",
                                    "");
    CAPTURE(argument);

    const std::vector<const char *> arguments = started({ argument });
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE_FALSE(commandLineArgs.Take("--level").has_value());
    REQUIRE(StatusCode::InvalidCommandLineArgs == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - a switch is only on or off", "[application][commandline]") {
    SECTION("on and off") {
        const auto [argument, expected] = GENERATE(std::pair{ "--validation=on", true }, std::pair{ "--validation=off", false });

        const std::vector<const char *> arguments = started({ argument });
        CommandLineArgs commandLineArgs(arguments);

        REQUIRE(commandLineArgs.TakeSwitch("--validation") == expected);
        REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
    }

    SECTION("anything else stays") {
        const char *argument =
            GENERATE("--validation", "--validation=", "--validation=1", "--validation=ON", "--validation=on ", "--validation=onoff", "--validation=o");
        CAPTURE(argument);

        const std::vector<const char *> arguments = started({ argument });
        CommandLineArgs commandLineArgs(arguments);

        REQUIRE_FALSE(commandLineArgs.TakeSwitch("--validation").has_value());
        REQUIRE(StatusCode::InvalidCommandLineArgs == commandLineArgs.CheckAllTaken());
    }
}

TEST_CASE("CommandLineArgs - the last of several counts", "[application][commandline]") {
    const std::vector<const char *> arguments = started({ "--level=town", "--validation=on", "--level=forest", "--validation=off" });
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE(commandLineArgs.Take("--level") == "forest");
    REQUIRE(commandLineArgs.TakeSwitch("--validation") == false);
    REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
}

TEST_CASE("CommandLineArgs - a wrong value is reported even beside a right one", "[application][commandline]") {
    const std::vector<const char *> arguments = started({ "--validation=on", "--validation=yes", "--level=town", "--level=" });
    CommandLineArgs commandLineArgs(arguments);

    REQUIRE(commandLineArgs.TakeSwitch("--validation") == true);
    REQUIRE(commandLineArgs.Take("--level") == "town");

    const std::string log = logOfCheck(commandLineArgs, StatusCode::InvalidCommandLineArgs);
    REQUIRE(log.contains("\"--validation=yes\""));
    REQUIRE(log.contains("\"--level=\""));
    REQUIRE(std::ranges::count(log, '\n') == 2);
}

TEST_CASE("CommandLineArgs - what it logs can't harm the terminal or fake a line", "[application][commandline]") {
    const std::vector<const char *> arguments = started({ "\x1b[2J\x1b]0;title\x07\r\n[INFO] all is well\x7f\xff{}{:s}%n" });
    const CommandLineArgs commandLineArgs(arguments);

    const std::string log = logOfCheck(commandLineArgs, StatusCode::InvalidCommandLineArgs);

    // The log must be a single line that only contains printable characters.
    REQUIRE(log.ends_with('\n'));
    REQUIRE(std::ranges::all_of(log.substr(0, log.size() - 1), [](char c) { return c >= ' ' && c <= '~'; }));
    REQUIRE(log.contains("[INFO] all is well"));
    REQUIRE(log.contains("{}{:s}%n"));
}

TEST_CASE("CommandLineArgs - survives very long and very many arguments", "[application][commandline]") {
    const std::string text(1 << 20, 'x');

    SECTION("a long value is returned whole") {
        const std::string argument = "--level=" + text;
        const std::vector<const char *> arguments = started({ argument.c_str() });
        CommandLineArgs commandLineArgs(arguments);

        REQUIRE((commandLineArgs.Take("--level") == text));
        REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
    }

    SECTION("a long unknown argument is cut in the log") {
        const std::vector<const char *> arguments = started({ text.c_str() });
        CommandLineArgs commandLineArgs(arguments);

        REQUIRE_FALSE(commandLineArgs.Take("--level").has_value());

        const std::string log = logOfCheck(commandLineArgs, StatusCode::InvalidCommandLineArgs);
        REQUIRE(log.size() <= 2048);
        REQUIRE(log.ends_with("x\n"));
    }

    SECTION("the same argument 100,000 times") {
        std::vector<const char *> arguments(100'000, "--level=town");
        arguments.push_back("--level=forest");
        CommandLineArgs commandLineArgs(arguments);

        REQUIRE(commandLineArgs.Take("--level") == "forest");
        REQUIRE(StatusCode::Successful == commandLineArgs.CheckAllTaken());
    }
}
