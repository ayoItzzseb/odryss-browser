// ODRYSS - Windows path implementations.
#include "platform/paths.h"

#include <shlobj.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "util/log.h"
#include "util/strings.h"

namespace odr {
namespace {

// Paths are stored as UTF-8 throughout ODRYSS. Use explicit wide Windows APIs
// at the OS boundary; the ANSI code page is not necessarily UTF-8.
std::string WideToUtf8(const wchar_t* wide) {
  if (!wide || !*wide) return {};
  const int wide_length = ::lstrlenW(wide);
  if (wide_length <= 0) return {};
  const int byte_length = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, wide, wide_length, nullptr, 0, nullptr,
      nullptr);
  if (byte_length <= 0) return {};
  std::string utf8(static_cast<std::size_t>(byte_length), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, wide_length,
                          utf8.data(), byte_length, nullptr, nullptr) !=
      byte_length) {
    return {};
  }
  return utf8;
}

}  // namespace

std::string GetExeDir() {
  // Avoid MAX_PATH truncation and preserve non-ASCII characters in the
  // installation path when later filesystem helpers interpret strings as UTF-8.
  constexpr std::size_t kMaxPathChars = 32768;
  std::vector<wchar_t> buffer(512);
  DWORD length = 0;
  for (;;) {
    length = GetModuleFileNameW(nullptr, buffer.data(),
                                static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    if (static_cast<std::size_t>(length) < buffer.size()) break;
    if (buffer.size() >= kMaxPathChars) return {};
    buffer.resize(buffer.size() >= kMaxPathChars / 2
                       ? kMaxPathChars
                       : buffer.size() * 2);
  }

  std::wstring executable(buffer.data(), static_cast<std::size_t>(length));
  const std::size_t separator = executable.find_last_of(L"\\/");
  if (separator == std::wstring::npos) return {};
  executable.resize(separator);
  return WideToUtf8(executable.c_str());
}

std::string GetUserDir() {
  // Test/dev override: lets scripts/test-updater.ps1 (and the crash-recovery
  // test) run a fully isolated profile without touching the real
  // %LOCALAPPDATA%\ODRYSS data. Unset in normal use.
  if (const wchar_t* override_dir = _wgetenv(L"ODRYSS_USER_DIR")) {
    const std::string utf8_override = WideToUtf8(override_dir);
    if (!utf8_override.empty()) return utf8_override;
  }
  PWSTR known = nullptr;
  std::string base;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
    base = WideToUtf8(known);
    CoTaskMemFree(known);
  }
  if (base.empty()) base = "C:\\ProgramData\\ODRYSS";
  return PathJoin(base, "ODRYSS");
}

std::string GetDefaultDownloadDir() {
  PWSTR known = nullptr;
  std::string out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &known))) {
    out = WideToUtf8(known);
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
