module;

#include <cstddef>
#include <cstdio>

module vulkyrie.core.logger;

import std;

namespace Vulkyrie {

    constexpr std::string_view consoleLogPrefixes[] = {
        "\033[41m[FATAL] ", "\033[31m[ERROR] ", "\033[33m[WARN] ", "\033[32m[INFO] ", "\033[34m[DEBUG] ", "\033[90m[TRACE] ",
    };

    void ConsoleLogSink::LogMessage(LogLevel logLevel, LogSite site, std::string_view fmt, std::format_args args) {
        std::array<char, LOG_BUFFER_SIZE> buffer;

        const std::string_view prefix = consoleLogPrefixes[static_cast<size_t>(logLevel)];

        auto out = buffer.data();

        constexpr std::string_view reset = "\033[0m\n";
        static_assert(LOG_BUFFER_SIZE > reset.size(), "Log buffer must have room for the ANSI reset sequence.");

        // Copy the prefix, and leave room for the reset sequence.
        const size_t prefixSize = std::min(prefix.size(), buffer.size() - reset.size());

        std::memcpy(out, prefix.data(), prefixSize);
        out += prefixSize;

        // Write "<file> (<line>): " and then the message straight into the rest of the buffer, and cut off what doesn't
        // fit. This way, logging never allocates heap memory.
        size_t available = buffer.size() - reset.size() - prefixSize;

        const size_t siteSize = FormatSiteToBuffer(out, available, site.FileName, site.Line);
        out += siteSize;
        available -= siteSize;

        out += FormatToBuffer(out, available, fmt, args);

        // Append the ANSI reset sequence and a newline.
        std::memcpy(out, reset.data(), reset.size());
        out += reset.size();

        FILE *stream = (logLevel == LogLevel::Error || logLevel == LogLevel::Fatal) ? stderr : stdout;

        // The formatting above only used this call's own stack buffer. The lock keeps the write and the flush together,
        // so that messages from different worker threads never mix.
        const std::lock_guard<std::mutex> lock(_mutex);
        std::fwrite(buffer.data(), 1, static_cast<size_t>(out - buffer.data()), stream);
        std::fflush(stream);
    }

} // namespace Vulkyrie
