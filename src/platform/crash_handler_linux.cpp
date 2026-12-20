// ODRYSS - Linux crash handler stub: unclean-shutdown marker + crash record.
// See crash_handler.h. Linux builds record the crash kind and timestamp in
// logs/crash-pending.txt (no minidump writer; minidumps are Windows-only).
#include "platform/crash_handler.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <string>

#include <unistd.h>

#include "util/strings.h"

namespace odr {
namespace crash {

namespace {

constexpr const char* kRunningMarker = "session.running";
constexpr const char* kCrashRecord = "crash-pending.txt";

std::string g_logs_dir;
bool g_previous_crashed = false;
const char* g_signal_kind = nullptr;

std::string IsoNow() {
  std::time_t t = std::time(nullptr);
  std::tm tm_utc;
  gmtime_r(&t, &tm_utc);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
  return buf;
}

void WriteCrashRecord(const char* kind, const char* code) {
  std::string text = "time=" + IsoNow() + "\nkind=" + kind + "\ncode=" + code +
                     "\naddress=\ndump=\n";
  std::string path = PathJoin(g_logs_dir, kCrashRecord);
  FILE* f = std::fopen(path.c_str(), "wb");
  if (f) {
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
  }
}

void OnTerminate() {
  WriteCrashRecord("terminate", "0xE0000001");
  std::_Exit(3);
}

void OnSignal(int sig) {
  switch (sig) {
    case SIGABRT: WriteCrashRecord(g_signal_kind ? g_signal_kind : "abort", "0x6"); break;
    case SIGSEGV: WriteCrashRecord("unhandled-exception", "0xB"); break;
    case SIGFPE: WriteCrashRecord("unhandled-exception", "0x8"); break;
    case SIGILL: WriteCrashRecord("unhandled-exception", "0x4"); break;
    default: WriteCrashRecord("unhandled-exception", "0x0"); break;
  }
  _exit(128 + sig);
}

}  // namespace

bool InstallCrashHandler(const std::string& logs_dir) {
  g_logs_dir = logs_dir;
  const std::string marker = PathJoin(logs_dir, kRunningMarker);
  g_previous_crashed = FileExists(marker);
  WriteFileBytes(marker, "pid=" + std::to_string(getpid()) + "\nstarted=" + IsoNow() + "\n");
  std::set_terminate(OnTerminate);
  std::signal(SIGABRT, OnSignal);
  std::signal(SIGSEGV, OnSignal);
  std::signal(SIGFPE, OnSignal);
  std::signal(SIGILL, OnSignal);
  return g_previous_crashed;
}

bool PreviousRunCrashed() { return g_previous_crashed; }

void MarkCleanShutdown() {
  if (g_logs_dir.empty()) return;
  std::remove(PathJoin(g_logs_dir, kRunningMarker).c_str());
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
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string key = line.substr(0, eq), val = line.substr(eq + 1);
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
  if (k == "terminate") std::terminate();
  if (k == "abort") std::abort();
  g_signal_kind = "abort";
  std::abort();
}

}  // namespace crash
}  // namespace odr
