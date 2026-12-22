module;

#include <cstdio>

export module vulkyrie.core.internal.file_log_sink;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;

export namespace Vulkyrie {
    class FileLogSink final : public LogSink {
    public:
        StatusCode Initialize() override;
        void LogMessage(LogLevel logLevel, LogSite site, std::string_view fmt, std::format_args args) override;
        ~FileLogSink() override;

    private:
        /** @brief Guards `_logFile`'s lifetime and serializes writes from worker threads. */
        std::mutex _mutex;
        FILE *_logFile;
    };
} // namespace Vulkyrie
