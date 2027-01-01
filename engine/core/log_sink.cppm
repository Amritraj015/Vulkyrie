module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.logger:log_sink;

import std;
import vulkyrie.core.status_codes;

export namespace Vulkyrie {

    /** @brief Where a log call is in the source code. The logging macros fill it in, so that no message has to repeat
     * it in its format string. */
    struct LogSite {
    public:
        /** @brief The file name without its directory. */
        std::string_view FileName;

        /** @brief The line of the log call. */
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

} // namespace Vulkyrie
