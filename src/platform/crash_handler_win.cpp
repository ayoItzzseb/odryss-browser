// ODRYSS - Windows crash handler (minidumps) + unclean-shutdown marker.
// See crash_handler.h. Uses dbghelp's MiniDumpWriteDump and raw Win32 file
// APIs only: the crash path must not allocate through the possibly-corrupted
// C runtime heap, take locks, or call back into CEF.
#include "platform/crash_handler.h"

#include <windows.h>
#include <dbghelp.h>

#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

#include "util/strings.h"

namespace odr {
namespace crash {

namespace {

constexpr const char* kRunningMarker = "session.running";
constexpr const char* kCrashRecord = "crash-pending.txt";

std::string g_logs_dir;
bool g_previous_crashed = false;
volatile LONG g_handling = 0;
const char* g_forced_kind = nullptr;

std::wstring Widen(const std::string& s) {
  if (s.empty()) return std::wstring();
  int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  if (len <= 0) return std::wstring();
  std::wstring w(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], len);
  if (!w.empty() && w.back() == L'\0') w.pop_back();
  return w;
}

std::string TimestampForFile() {
  SYSTEMTIME st;
  GetSystemTime(&st);
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04u%02u%02u-%02u%02u%02u", st.wYear,
                st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buf;
}

std::string TimestampIso() {
  SYSTEMTIME st;
  GetSystemTime(&st);
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear,
                st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buf;
}

HANDLE OpenForWrite(const std::string& path, bool append) {
  // The normal log handle is still open (write access) when this runs, so
  // this open must allow write sharing or it fails with a sharing violation.
  return CreateFileW(Widen(path).c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE,
                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                     nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS,
                     FILE_ATTRIBUTE_NORMAL, nullptr);
}

void WriteAll(HANDLE h, const std::string& data) {
  if (h == INVALID_HANDLE_VALUE || data.empty()) return;
  DWORD written = 0;
  WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
}

void AppendLogLine(const std::string& path, const char* fmt, ...) {
  char buf[1024];
  va_list args;
  va_start(args, fmt);
  int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, args);
  va_end(args);
  if (n <= 0) return;
  if (n > static_cast<int>(sizeof(buf) - 3)) n = sizeof(buf) - 3;
  buf[n++] = '\n';
  buf[n] = '\0';
  HANDLE h = OpenForWrite(path, true);
  if (h != INVALID_HANDLE_VALUE) {
    WriteAll(h, std::string(buf, static_cast<size_t>(n)));
    CloseHandle(h);
  }
}

std::string DescribeAddress(const void* address) {
  char buf[64];
  if (!address) return "0x0";
  HMODULE mod = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         static_cast<LPCSTR>(address), &mod)) {
    char path[MAX_PATH] = {0};
    if (GetModuleFileNameA(mod, path, MAX_PATH) > 0) {
      const char* base = std::strrchr(path, '\\');
      base = base ? base + 1 : path;
      unsigned long long offset =
          reinterpret_cast<unsigned long long>(address) -
          reinterpret_cast<unsigned long long>(mod);
      std::snprintf(buf, sizeof(buf), "%s+0x%llX", base, offset);
      return buf;
    }
  }
  std::snprintf(buf, sizeof(buf), "0x%p", address);
  return buf;
}

// Async-signal-friendly: raw Win32 file I/O and stack buffers only.
void WriteCrashArtifacts(EXCEPTION_POINTERS* info, const char* kind,
                         unsigned long code_override) {
  const std::string stamp = TimestampForFile();
  const std::string iso = TimestampIso();
  const std::string dump_path =
      PathJoin(g_logs_dir, "crash-" + stamp + ".dmp");

  unsigned long code = code_override;
  const void* address = nullptr;
  if (info && info->ExceptionRecord) {
    code = static_cast<unsigned long>(info->ExceptionRecord->ExceptionCode);
    address = info->ExceptionRecord->ExceptionAddress;
  }

  // 1. Minidump.
  bool dumped = false;
  {
    HANDLE file = OpenForWrite(dump_path, false);
    if (file != INVALID_HANDLE_VALUE) {
      MINIDUMP_EXCEPTION_INFORMATION mei;
      mei.ThreadId = GetCurrentThreadId();
      mei.ExceptionPointers = info;
      mei.ClientPointers = FALSE;
      MINIDUMP_TYPE type = static_cast<MINIDUMP_TYPE>(
          MiniDumpNormal | MiniDumpWithThreadInfo |
          MiniDumpWithIndirectlyReferencedMemory);
      BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                                  file, type,
                                  info ? &mei : nullptr, nullptr, nullptr);
      dumped = ok != FALSE;
      CloseHandle(file);
    }
  }

  // 2. Crash record for the next start (diagnostics + restore-after-crash).
  const std::string addr = DescribeAddress(address);
  char code_buf[32];
  std::snprintf(code_buf, sizeof(code_buf), "0x%08lX", code & 0xFFFFFFFFul);
  std::string text;
  text.reserve(256);
  text += "time=" + iso + "\n";
  text += std::string("kind=") + (kind ? kind : "unhandled-exception") + "\n";
  text += std::string("code=") + code_buf + "\n";
  text += "address=" + addr + "\n";
  text += "dump=" + (dumped ? dump_path : std::string()) + "\n";
  HANDLE h = OpenForWrite(PathJoin(g_logs_dir, kCrashRecord), false);
  if (h != INVALID_HANDLE_VALUE) {
    WriteAll(h, text);
    CloseHandle(h);
  }

  // 3. Append a line to the normal log (append-only, survives the crash).
  AppendLogLine(PathJoin(g_logs_dir, "odryss.log"),
                "ERROR crash: %s code=%s address=%s dump=%s",
                kind ? kind : "unhandled-exception", code_buf, addr.c_str(),
                dumped ? dump_path.c_str() : "(not written)");

  // Keep the faulting thread alive just long enough for the dump to flush.
  if (dumped) Sleep(50);
}

LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* info) {
  // Only the first thread to reach the filter writes artifacts; others exit.
  if (InterlockedExchange(&g_handling, 1) != 0) {
    return EXCEPTION_EXECUTE_HANDLER;
  }
  const char* kind = g_forced_kind ? g_forced_kind : "unhandled-exception";
  WriteCrashArtifacts(info, kind, 0);
  return EXCEPTION_EXECUTE_HANDLER;
}

void OnTerminate() {
  if (InterlockedExchange(&g_handling, 1) != 0) {
    TerminateProcess(GetCurrentProcess(), 3);
  }
  WriteCrashArtifacts(nullptr, "terminate", 0xE0000001ul);
  TerminateProcess(GetCurrentProcess(), 3);
}

void OnAbortSignal(int) {
  // Turn the CRT abort into a real SEH exception so the handler can capture
  // a minidump (raise is non-continuable, so the process ends afterwards).
  if (!g_forced_kind) g_forced_kind = "abort";
  RaiseException(0x40000015ul, EXCEPTION_NONCONTINUABLE, 0, nullptr);
}

}  // namespace

bool InstallCrashHandler(const std::string& logs_dir) {
  g_logs_dir = logs_dir;
  const std::string marker = PathJoin(logs_dir, kRunningMarker);
  g_previous_crashed = FileExists(marker);

  // Record this run (overwrites the previous run's marker).
  SYSTEMTIME st;
  GetSystemTime(&st);
  char payload[160];
  std::snprintf(payload, sizeof(payload),
                "pid=%lu\nstarted=%04u-%02u-%02uT%02u:%02u:%02uZ\n",
                GetCurrentProcessId(), st.wYear, st.wMonth, st.wDay, st.wHour,
                st.wMinute, st.wSecond);
  WriteFileBytes(marker, payload);

  SetUnhandledExceptionFilter(UnhandledFilter);
  std::set_terminate(OnTerminate);
  std::signal(SIGABRT, OnAbortSignal);
  std::signal(SIGFPE, OnAbortSignal);
  std::signal(SIGILL, OnAbortSignal);
  std::signal(SIGSEGV, OnAbortSignal);
  return g_previous_crashed;
}

bool PreviousRunCrashed() { return g_previous_crashed; }

void MarkCleanShutdown() {
  if (g_logs_dir.empty()) return;
  DeleteFileW(Widen(PathJoin(g_logs_dir, kRunningMarker)).c_str());
}

CrashRecord ReadLastCrash(const std::string& logs_dir) {
  CrashRecord rec;
  std::string text;
  if (!ReadFileBytes(PathJoin(logs_dir, kCrashRecord), &text) || text.empty() ||
      text.size() > 8192) {
    return rec;
  }
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    std::string line =
        text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? text.size() : nl + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
      line.pop_back();
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string key = line.substr(0, eq);
    std::string val = line.substr(eq + 1);
    if (key == "time") rec.time = val;
    else if (key == "kind") rec.kind = val;
    else if (key == "code") rec.code = val;
    else if (key == "address") rec.address = val;
    else if (key == "dump") rec.dump_path = val;
  }
  rec.found = !rec.time.empty() || !rec.kind.empty();
  return rec;
}

void TriggerCrashForTesting(const char* kind) {
  std::string k = kind ? kind : "";
  if (k == "terminate") {
    std::terminate();
  }
  if (k == "abort") {
    g_forced_kind = "abort";
    std::abort();
  }
  if (k == "throw") {
    // Uncaught C++ exception -> std::terminate.
    throw std::exception();
  }
  // Default: a REAL access violation in this module, so the record's
  // faulting address points at ODRYSS code (not at RaiseException).
  g_forced_kind = "access-violation";
  volatile int* fault = nullptr;
  *fault = 1;
  std::abort();  // Unreachable unless the fault was somehow handled.
}

}  // namespace crash
}  // namespace odr
