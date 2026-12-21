module;

#include "vulkyrie_macros.h"

#include <cstddef>
#include <format>
#include <memory>
#include <string_view>

export module vulkyrie.core.logger;

import vulkyrie.core.status_codes;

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

    /** @brief Where a log call was written. Captured by the logging macros so a message can name its origin
     * without the caller repeating it in every format string. */
    struct LogSite {
    public:
        /** @brief File name only, with the directory already stripped. */
        std::string_view FileName;

        /** @brief Line the log call sits on. */
        int Line = 0;
    };

    /** @brief This `enum` defines various log levels for logging messages. */
    enum class LogLevel {
        Fatal = VULKYRIE_FATAL_LEVEL_LOG, // Represents fatal errors that cause the application to terminate.
        Error = VULKYRIE_ERROR_LEVEL_LOG, // Represents error conditions that need attention.
        Warn = VULKYRIE_WARN_LEVEL_LOG,   // Represents warning conditions that are not critical.
        Info = VULKYRIE_INFO_LEVEL_LOG,   // Represents informational messages.
        Debug = VULKYRIE_DEBUG_LEVEL_LOG, // Represents debug-level messages for development and troubleshooting.
        Trace = VULKYRIE_TRACE_LEVEL_LOG, // Represents trace-level messages for detailed debugging.
    };

    class LogSink {
    public:
        virtual ~LogSink() = default;

        /** Initializes the logger. */
        virtual StatusCode Initialize() {
            return StatusCode::Successful;
        }

        virtual void LogMessage(LogLevel logLevel, LogSite site, std::string_view fmt, std::format_args args) = 0;

    protected:
        static constexpr unsigned short LOG_BUFFER_SIZE = 2048;
    };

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
