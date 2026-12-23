module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.logger;

import std;
import vulkyrie.core.status_codes;

export import :log_sink;

// Private: nothing in these is exported.
export import :internal.console_log_sink;
export import :internal.file_log_sink;
export import :internal.log_formatting;

export namespace Vulkyrie {

    enum class LoggerType { Console, File };

    /** @brief Strips the directory from a path, leaving just the file name.
     *
     * `consteval` so the scan happens entirely at compile time: `__FILE__` expands to whatever path the build
     * system handed the compiler, which for this project is absolute, and no log call should pay to walk it. */
    [[nodiscard]] consteval std::string_view FileNameFromPath(std::string_view path) {
        const std::size_t separator = path.find_last_of("/\\");

        return separator == std::string_view::npos ? path : path.substr(separator + 1);
    }

    class Logger {
    public:
        // Deleted copy constructor and assignment operator to prevent copies.
        Logger(const Logger &) = delete;
        Logger &operator=(const Logger &) = delete;

        Logger(Logger &&) = delete;
        Logger &operator=(Logger &&) = delete;

        static StatusCode InitializeLogger(LoggerType loggerType);

        template <typename... Args> static void Log(LogLevel logLevel, LogSite site, std::string_view fmt, Args &&...args) {
            if (nullptr == _logSink) return;
            _logSink->LogMessage(logLevel, site, fmt, std::make_format_args(args...));
        }

    private:
        static std::unique_ptr<LogSink> _logSink;
    };
} // namespace Vulkyrie
