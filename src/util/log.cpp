// ODRYSS - Logging implementation. See log.h.
#include "util/log.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace odr {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
LogLevel g_min_level = LogLevel::kInfo;

#if defined(_WIN32)
FILE* OpenLogFileUtf8(const std::string& path) {
  if (path.empty()) return nullptr;
  const int length = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()),
      nullptr, 0);
  if (length <= 0) return nullptr;
  std::wstring wide_path(static_cast<std::size_t>(length), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
                          static_cast<int>(path.size()), wide_path.data(),
                          length) != length) {
    return nullptr;
  }
  return _wfopen(wide_path.c_str(), L"ab");
}
#endif

const char* LevelTag(LogLevel level) {
  switch (level) {
    case LogLevel::kDebug: return "DEBUG";
    case LogLevel::kInfo: return "INFO";
    case LogLevel::kWarn: return "WARN";
    case LogLevel::kError: return "ERROR";
  }
  return "?????";
}

}  // namespace

void InitLogging(const std::string& log_file, LogLevel min_level) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_min_level = min_level;
  if (!log_file.empty() && !g_file) {
    // Open in append mode so startup diagnostics survive shutdown crashes.
#if defined(_WIN32)
    g_file = OpenLogFileUtf8(log_file);
#else
    g_file = std::fopen(log_file.c_str(), "ab");
#endif
  }
}

void ShutdownLogging() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_file) {
    std::fclose(g_file);
    g_file = nullptr;
  }
}

void LogMessage(LogLevel level, const char* file, int line, const char* fmt, ...) {
  if (static_cast<int>(level) < static_cast<int>(g_min_level)) return;

  char body[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(body, sizeof(body), fmt, args);
  va_end(args);

  // Basename only; do not log full paths (may contain user names).
  const char* base = file ? std::strrchr(file, '/') : nullptr;
  if (!base) base = file ? std::strrchr(file, '\\') : file;
  if (base) ++base;

  std::string line_text;
  {
    char stamp[64];
    std::time_t now = std::time(nullptr);
    std::tm tm_now{};
#if defined(_WIN32)
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm_now);
    char head[1400];
    std::snprintf(head, sizeof(head), "%s [%s] %s (%s:%d)", stamp,
                  LevelTag(level), body, base, line);
    line_text = head;
  }

  std::lock_guard<std::mutex> lock(g_mutex);
  std::fprintf(stderr, "%s\n", line_text.c_str());
#if defined(_WIN32)
  OutputDebugStringA((line_text + "\n").c_str());
#endif
  if (g_file) {
    std::fprintf(g_file, "%s\n", line_text.c_str());
    std::fflush(g_file);
  }
}

}  // namespace odr
