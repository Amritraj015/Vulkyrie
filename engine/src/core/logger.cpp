module;

#include "vulkyrie_macros.h"

#include <memory>

module vulkyrie.core.logger;

import vulkyrie.types;
import vulkyrie.core.console_log_sink;
import vulkyrie.core.file_log_sink;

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
