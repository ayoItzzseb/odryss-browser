// ODRYSS - Linux process statistics via /proc.
#include "platform/process_stats.h"

#include <dirent.h>

#include "util/strings.h"

namespace odr {

std::vector<ProcessInfo> ProcessStats::Snapshot() {
  std::vector<ProcessInfo> out;
  DIR* dir = opendir("/proc");
  if (!dir) return out;
  struct dirent* entry;
  while ((entry = readdir(dir)) != nullptr) {
    if (!std::isdigit(static_cast<unsigned char>(entry->d_name[0]))) continue;
    std::string base = std::string("/proc/") + entry->d_name;

    std::string cmdline;
    if (!ReadFileBytes(base + "/cmdline", &cmdline)) continue;
    // Arguments are NUL-separated; skip processes that are not ODRYSS.
    if (cmdline.empty()) continue;
    std::string exe = cmdline.substr(0, cmdline.find('\0'));
    if (PathFileName(exe) != "odryss") continue;

    std::string status;
    if (ReadFileBytes(base + "/status", &status)) {
      ProcessInfo info;
      info.pid = std::atoll(entry->d_name);
      if (Contains(cmdline, "--type=renderer")) info.type = "renderer";
      else if (Contains(cmdline, "--type=gpu-process")) info.type = "gpu";
      else if (Contains(cmdline, "--type=utility")) info.type = "utility";
      else if (Contains(cmdline, "--type=network")) info.type = "network";
      else if (Contains(cmdline, "--type=")) info.type = "other";
      else info.type = "browser";

      size_t pos = status.find("VmRSS:");
      if (pos != std::string::npos) {
        size_t end = status.find("kB", pos);
        std::string value = Trim(status.substr(pos + 6, end - pos - 6));
        info.memory_kb = std::atoll(value.c_str());
      }
      out.push_back(info);
    }
  }
  closedir(dir);
  return out;
}

}  // namespace odr
