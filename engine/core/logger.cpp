module;

#include "vulkyrie_macros.h"

module vulkyrie.core.logger;

import std;
import vulkyrie.core.types;
import vulkyrie.core.internal.console_log_sink;
import vulkyrie.core.internal.file_log_sink;

namespace Vulkyrie {
    // Define the static member variable
    Scope<LogSink> Logger::_logSink = nullptr;

    StatusCode Logger::InitializeLogger(LoggerType loggerType) {
        switch (loggerType) {
            case LoggerType::Console:
                _logSink = CreateScope<ConsoleLogSink>();
                break;
            case LoggerType::File:
                _logSink = CreateScope<FileLogSink>();
                break;
            default:
                return StatusCode::UnsupportedLoggerType;
        }

        return _logSink->Initialize();
    }

} // namespace Vulkyrie
