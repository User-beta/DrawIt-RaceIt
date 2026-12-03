// Logging. The platform layer installs a sink (log file, debugger, console).
#pragma once

#include "base.h"

enum class LogLevel : u8 { Info, Warn, Error };

typedef void (*LogSink)(LogLevel level, const char* message);
void log_set_sink(LogSink sink);
void log_msg(LogLevel level, const char* fmt, ...) PRINTF_FMT(2, 3);

#define LOG_INFO(...) log_msg(LogLevel::Info, __VA_ARGS__)
#define LOG_WARN(...) log_msg(LogLevel::Warn, __VA_ARGS__)
#define LOG_ERROR(...) log_msg(LogLevel::Error, __VA_ARGS__)
