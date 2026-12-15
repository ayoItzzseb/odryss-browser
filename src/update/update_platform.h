// ODRYSS - Platform port for the updater (HTTP + hashing + process spawn).
//
// The updater core (update_service) is platform-neutral; these functions are
// the only OS-specific surface. Windows implementation: WinHTTP with default
// Schannel certificate validation (NEVER disabled), SHA-256 via CNG/BCrypt,
// detached process spawn via CreateProcessW.
#ifndef ODRYSS_UPDATE_UPDATE_PLATFORM_H_
#define ODRYSS_UPDATE_UPDATE_PLATFORM_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace odr {
namespace update {

struct HttpResponse {
  bool ok = false;          // got an HTTP status back
  long status = 0;
  std::string body;
  std::string error;        // transport-level failure description
};

struct DownloadProgress {
  int64_t received = 0;
  int64_t total = 0;        // 0 when the server does not report a length
};

using ProgressFn = std::function<bool(const DownloadProgress&)>;  // false=cancel

struct DownloadResult {
  bool ok = false;
  bool cancelled = false;
  std::string sha256_hex;   // lowercase hex of the downloaded bytes
  int64_t bytes = 0;
  std::string error;
};

/// Response body cap for HttpGet (manifests, release feeds).
inline constexpr int64_t kMaxHttpGetBody = 16 * 1024 * 1024;

HttpResponse HttpGet(const std::string& url,
                     const std::vector<std::pair<std::string, std::string>>& headers,
                     int timeout_ms);

/// Streams |url| to |dest_path|. Writes to "<dest>.part" and renames to
/// |dest_path| only on success, so a partial download can never be mistaken
/// for a complete package. SHA-256 is computed while streaming.
DownloadResult DownloadToFile(const std::string& url,
                              const std::string& dest_path,
                              int64_t max_bytes,
                              const ProgressFn& on_progress,
                              std::atomic<bool>* cancel);

/// SHA-256 of a file on disk (used to cross-check the package later).
bool Sha256File(const std::string& path, std::string* hex_out);

/// Deletes a file given a UTF-8 path (portable across the updater targets).
bool DeleteFileUtf8(const std::string& path);

/// Starts a fully detached process (survives the browser exiting).
/// |exe| is the program, |args| the raw command-line tail. Returns pid > 0.
int SpawnDetached(const std::string& exe, const std::string& args);

/// true when the updater's platform layer is functional (Windows).
bool PlatformUpdaterSupported();

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_UPDATE_PLATFORM_H_
