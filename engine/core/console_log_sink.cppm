export module vulkyrie.core.logger:internal.console_log_sink;

import std;
import :log_sink;

namespace Vulkyrie {

    class ConsoleLogSink final : public LogSink {
    public:
        void LogMessage(LogLevel logLevel, LogSite site, std::string_view fmt, std::format_args args) override;

    private:
        /** @brief Keeps each write and its flush together, so that messages from different worker threads never mix. */
        std::mutex _mutex;
    };

} // namespace Vulkyrie
