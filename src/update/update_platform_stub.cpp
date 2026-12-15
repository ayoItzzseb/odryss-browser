// ODRYSS - Non-Windows stub of the updater platform port.
//
// The updater UI/bridge stays functional (it can report status and open the
// releases page) but network operations answer honestly: automatic updates
// are Windows-only until a Linux port of the platform layer lands. All pure
// logic (semver, manifest, release selection, URL allow-list) is shared and
// unit-tested on every platform.
#include "update/update_platform.h"

namespace odr {
namespace update {

HttpResponse HttpGet(
    const std::string&,  // url
    const std::vector<std::pair<std::string, std::string>>&,
    int) {
  HttpResponse out;
  out.error = "automatic updates are not supported on this platform yet";
  return out;
}

DownloadResult DownloadToFile(const std::string&, const std::string&,
                              int64_t, const ProgressFn&,
                              std::atomic<bool>*) {
  DownloadResult out;
  out.error = "automatic updates are not supported on this platform yet";
  return out;
}

bool Sha256File(const std::string&, std::string*) { return false; }

bool DeleteFileUtf8(const std::string&) { return false; }

int SpawnDetached(const std::string&, const std::string&) { return 0; }

bool PlatformUpdaterSupported() { return false; }

}  // namespace update
}  // namespace odr
