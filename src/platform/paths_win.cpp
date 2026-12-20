// ODRYSS - Windows path implementations.
#include "platform/paths.h"

#include <shlobj.h>

#include <cstdlib>

#include "util/log.h"
#include "util/strings.h"

namespace odr {

std::string GetExeDir() {
  char buf[MAX_PATH];
  DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  if (len == 0 || len >= MAX_PATH) return "";
  std::string exe(buf, len);
  size_t pos = exe.find_last_of("\\/");
  return pos == std::string::npos ? "" : exe.substr(0, pos);
}

std::string GetUserDir() {
  // Test/dev override: lets scripts/test-updater.ps1 (and the crash-recovery
  // test) run a fully isolated profile without touching the real
  // %LOCALAPPDATA%\ODRYSS data. Unset in normal use.
  if (const char* override_dir = std::getenv("ODRYSS_USER_DIR")) {
    if (*override_dir) return std::string(override_dir);
  }
  PWSTR known = nullptr;
  std::string base;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
    // Convert UTF-16 wide path to UTF-8.
    int len = WideCharToMultiByte(CP_UTF8, 0, known, -1, nullptr, 0, nullptr, nullptr);
    if (len > 0) {
      std::string narrow(len - 1, '\0');
      WideCharToMultiByte(CP_UTF8, 0, known, -1, &narrow[0], len, nullptr, nullptr);
      base = narrow;
    }
    CoTaskMemFree(known);
  }
  if (base.empty()) base = "C:\\ProgramData\\ODRYSS";
  return PathJoin(base, "ODRYSS");
}

std::string GetDefaultDownloadDir() {
  PWSTR known = nullptr;
  std::string out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &known))) {
    int len = WideCharToMultiByte(CP_UTF8, 0, known, -1, nullptr, 0, nullptr, nullptr);
    if (len > 0) {
      std::string narrow(len - 1, '\0');
      WideCharToMultiByte(CP_UTF8, 0, known, -1, &narrow[0], len, nullptr, nullptr);
      out = narrow;
    }
    CoTaskMemFree(known);
  }
  return out;
}

std::string MakeUniquePath(const std::string& path) {
  if (!FileExists(path)) return path;
  std::string ext = PathExtension(path);
  std::string stem = path.substr(0, path.size() - ext.size());
  for (int i = 1; i < 1000; ++i) {
    std::string candidate = stem + " (" + std::to_string(i) + ")" + ext;
    if (!FileExists(candidate)) return candidate;
  }
  return path;
}

}  // namespace odr
