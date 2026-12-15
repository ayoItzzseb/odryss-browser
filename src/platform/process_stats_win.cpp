// ODRYSS - Windows process statistics.
#include "platform/process_stats.h"

#include <windows.h>

#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <string>
#include <vector>

#include "util/strings.h"

namespace odr {

namespace {

/// Converts a Win32 wide string to UTF-8. CEF's target properties define
/// UNICODE/_UNICODE, so PROCESSENTRY32::szExeFile is a WCHAR buffer; the
/// narrow string helpers below need UTF-8. Same idiom as paths_win.cpp.
std::string WideToUtf8(const WCHAR* wide) {
  if (!wide || !*wide) return "";
  int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0,
                                nullptr, nullptr);
  if (len <= 0) return "";
  std::string utf8(len - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide, -1, &utf8[0], len, nullptr, nullptr);
  return utf8;
}

}  // namespace

std::vector<ProcessInfo> ProcessStats::Snapshot() {
  std::vector<ProcessInfo> out;
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return out;

  PROCESSENTRY32 pe;
  pe.dwSize = sizeof(pe);
  if (!Process32First(snapshot, &pe)) {
    CloseHandle(snapshot);
    return out;
  }

  do {
    // szExeFile is WCHAR[260] in UNICODE builds; convert to UTF-8 first.
    std::string name = AsciiLower(WideToUtf8(pe.szExeFile));
    if (name != "odryss.exe") continue;
    HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
                              FALSE, pe.th32ProcessID);
    if (!proc) continue;

    PROCESS_MEMORY_COUNTERS_EX pmc;
    pmc.cb = sizeof(pmc);
    ProcessInfo info;
    info.pid = pe.th32ProcessID;
    if (GetProcessMemoryInfo(proc,
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
      info.memory_kb = static_cast<int64_t>(pmc.WorkingSetSize / 1024);
    }
    CloseHandle(proc);
    out.push_back(info);
  } while (Process32Next(snapshot, &pe));

  CloseHandle(snapshot);

  // Sort by PID; the first is the main (browser) process. Children are
  // classified conservatively: a full --type= classification would require
  // reading the command line from the PEB, which we deliberately avoid.
  std::sort(out.begin(), out.end(),
            [](const ProcessInfo& a, const ProcessInfo& b) {
              return a.pid < b.pid;
            });
  for (size_t i = 0; i < out.size(); ++i) {
    out[i].type = i == 0 ? "browser" : "renderer";
  }
  return out;
}

}  // namespace odr
