// ODRYSS - Child process memory statistics for the diagnostics page.
#ifndef ODRYSS_PLATFORM_PROCESS_STATS_H_
#define ODRYSS_PLATFORM_PROCESS_STATS_H_

#include <cstdint>
#include <string>
#include <vector>

namespace odr {

struct ProcessInfo {
  int64_t pid = 0;
  std::string type;      // "browser", "renderer", "gpu", "utility", "network", "other"
  int64_t memory_kb = 0;
};

class ProcessStats {
 public:
  /// Snapshots ODRYSS's own processes with their memory usage.
  /// Windows: Toolhelp32 + psapi. Linux: /proc.
  static std::vector<ProcessInfo> Snapshot();
};

}  // namespace odr

#endif  // ODRYSS_PLATFORM_PROCESS_STATS_H_
