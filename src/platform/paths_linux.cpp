// ODRYSS - Linux path implementations.
#include "platform/paths.h"

#include <limits.h>
#include <unistd.h>

#include "util/strings.h"

namespace odr {

std::string GetExeDir() {
  char buf[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (len <= 0) return "";
  buf[len] = '\0';
  std::string exe(buf);
  size_t pos = exe.find_last_of('/');
  return pos == std::string::npos ? "" : exe.substr(0, pos);
}

std::string GetUserDir() {
  const char* override_dir = getenv("ODRYSS_USER_DIR");
  if (override_dir && *override_dir) return override_dir;
  const char* xdg = getenv("XDG_DATA_HOME");
  if (xdg && *xdg) return PathJoin(xdg, "odryss");
  const char* home = getenv("HOME");
  if (home && *home) return PathJoin(PathJoin(home, ".local/share"), "odryss");
  return "/tmp/odryss";
}

std::string GetDefaultDownloadDir() {
  const char* home = getenv("HOME");
  if (home && *home) {
    std::string dl = PathJoin(home, "Downloads");
    if (DirExists(dl)) return dl;
  }
  return home ? std::string(home) : std::string();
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
