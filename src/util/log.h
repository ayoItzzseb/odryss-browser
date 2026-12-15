// ODRYSS - Logging facility.
//
// Writes leveled, timestamped lines to stderr and (in the browser process)
// to a log file under the user data directory. Never log URLs by default
// (privacy): the caller must explicitly pass non-sensitive text. See
// SECURITY.md, section "Logging".
#ifndef ODRYSS_UTIL_LOG_H_
#define ODRYSS_UTIL_LOG_H_

#include <string>

namespace odr {

enum class LogLevel { kDebug = 0, kInfo = 1, kWarn = 2, kError = 3 };

/// Call once from the main process before CefInitialize.
/// |log_file| may be empty (stderr only).
void InitLogging(const std::string& log_file, LogLevel min_level);
void ShutdownLogging();

void LogMessage(LogLevel level, const char* file, int line, const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;

}  // namespace odr

#define ODRLOG_DEBUG(...) ::odr::LogMessage(::odr::LogLevel::kDebug, __FILE__, __LINE__, __VA_ARGS__)
#define ODRLOG_INFO(...)  ::odr::LogMessage(::odr::LogLevel::kInfo, __FILE__, __LINE__, __VA_ARGS__)
#define ODRLOG_WARN(...)  ::odr::LogMessage(::odr::LogLevel::kWarn, __FILE__, __LINE__, __VA_ARGS__)
#define ODRLOG_ERROR(...) ::odr::LogMessage(::odr::LogLevel::kError, __FILE__, __LINE__, __VA_ARGS__)

#endif  // ODRYSS_UTIL_LOG_H_
