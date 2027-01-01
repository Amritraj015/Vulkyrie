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

    /** @brief Removes the directory from a path, so that only the file name is left.
     *
     * It is `consteval`, so the search always happens at compile time. `__FILE__` is an absolute path in this project,
     * and no log call should spend time on searching it. */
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
