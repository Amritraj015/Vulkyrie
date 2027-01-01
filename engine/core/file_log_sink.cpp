module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.core.logger;

import std;

namespace Vulkyrie {

    FileLogSink::~FileLogSink() {
        const std::lock_guard<std::mutex> lock(_mutex);
        if (nullptr != _logFile) {
            std::fflush(_logFile);
            std::fclose(_logFile);
            _logFile = nullptr;
        }
    }

    StatusCode FileLogSink::Initialize() {
        const std::lock_guard<std::mutex> lock(_mutex);
#if defined(VE_PLATFORM_WINDOWS)
        fopen_s(&_logFile, "vulkyrie_log.txt", "a");
#else
        _logFile = std::fopen("vulkyrie_log.txt", "a");
#endif

        if (nullptr == _logFile) {
            return StatusCode::FailedToInitializeLogger;
        }

        return StatusCode::Successful;
    }

    constexpr std::string_view fileLogPrefixes[] = { "[FATAL] ", "[ERROR] ", "[WARN] ", "[INFO] ", "[DEBUG] ", "[TRACE] " };

    void FileLogSink::LogMessage(LogLevel logLevel, LogSite site, std::string_view fmt, std::format_args args) {
        std::array<char, LOG_BUFFER_SIZE> buffer;

        const std::string_view prefix = fileLogPrefixes[static_cast<size_t>(logLevel)];

        char *out = buffer.data();
        char *end = buffer.data() + buffer.size();

        // Leave room for the newline.
        const size_t writableSpace = buffer.size() > 1 ? buffer.size() - 1 : 0;

        // Copy the prefix.
        const size_t prefixSize = std::min(prefix.size(), writableSpace);

        std::memcpy(out, prefix.data(), prefixSize);
        out += prefixSize;

        // The space that is left, without the newline.
        const auto remaining = static_cast<size_t>(end - out);
        size_t available = remaining > 1 ? remaining - 1 : 0;

        // Write "<file> (<line>): " and then the message straight into the rest of the buffer, and cut off what doesn't
        // fit. This way, logging never allocates heap memory.
        const size_t siteSize = FormatSiteToBuffer(out, available, site.FileName, site.Line);
        out += siteSize;
        available -= siteSize;

        out += FormatToBuffer(out, available, fmt, args);

        // Append the newline.
        if (out < end) {
            *out++ = '\n';
        }

        // The formatting above only used this call's own stack buffer. The lock makes sure that `_logFile` stays open
        // during the write, and that messages from different worker threads never mix.
        const std::lock_guard<std::mutex> lock(_mutex);
        if (nullptr == _logFile) {
            return;
        }
        std::fwrite(buffer.data(), 1, static_cast<size_t>(out - buffer.data()), _logFile);
    }

} // namespace Vulkyrie
