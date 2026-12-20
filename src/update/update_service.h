// ODRYSS - Update service: the state machine behind Settings > About.
//
// States: idle -> checking -> (available | upToDate | failed) -> downloading
//         -> staged -> installing.
//
// Responsibilities:
//   * check GitHub Releases for a newer version (auto + manual), with
//     throttling and a cache so an offline machine never hammers the API;
//   * download + SHA-256-verify the update package (manifest AND
//     checksums.txt must both agree), stage it under the user update dir;
//   * hand the actual file swap to the external apply_update.ps1 helper
//     (the running browser must never overwrite its own executable);
//   * report every state change to the UI via BridgeEvents("updater.state").
//
// This file is CEF-free: HTTP, hashing and process spawning live in the
// platform port (update_platform.h). The browser shell schedules the
// periodic check and routes bridge calls here.
#ifndef ODRYSS_UPDATE_UPDATE_SERVICE_H_
#define ODRYSS_UPDATE_UPDATE_SERVICE_H_

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "settings/settings_service.h"
#include "update/update_config.h"

namespace odr {

class BridgeEvents;
class SettingsService;

namespace update {

enum class State {
  kIdle = 0,
  kChecking,
  kUpToDate,
  kAvailable,
  kDownloading,
  kStaged,
  kInstalling,
  kFailed,
};

const char* StateName(State s);

class UpdateService {
 public:
  UpdateService(SettingsService* settings, BridgeEvents* events);
  ~UpdateService();

  UpdateService(const UpdateService&) = delete;
  UpdateService& operator=(const UpdateService&) = delete;

  /// Automatic check (throttled by cache + min interval). Safe to call from
  /// any thread; the actual work runs on the worker thread.
  void CheckNow(bool manual);

  /// Starts downloading the selected update (no-op when none is available).
  void StartDownload();

  /// Cancels an in-flight download (safe no-op otherwise).
  void CancelDownload();

  /// "Remind me later": hides the banner for the offered version until the
  /// next browser start (in-memory only).
  void Snooze();

  /// Spawns the external apply_update.ps1 helper for a staged update.
  /// Returns false (and fills |error|) when nothing is staged or the helper
  /// could not be located/started.
  bool InstallNow(std::string* error);

  /// Writes the health marker the apply helper waits for, proving the new
  /// version started far enough to open its database. Called by the app
  /// shell on every successful startup.
  static void NoteHealthyStartup();

  /// Full status for the bridge/UI (single JSON object).
  std::string StatusJson();

  /// True when a newer version is staged and waiting for Restart & Update.
  bool HasStagedUpdate();

  /// Where update files live: <user_dir>/update.
  static std::string UpdateDir();

 private:
  struct Available {
    bool valid = false;
    std::string version;
    std::string tag;
    std::string notes;
    std::string published_at;
    bool prerelease = false;
    bool mandatory = false;
    std::string manifest_url;
    std::string signature_url;
    std::string package_url;
    std::string checksums_url;
  };

  struct Cache {
    int64_t last_check_ms = 0;      // last attempt (also failures)
    int64_t last_success_ms = 0;    // last successful feed parse
    std::string last_result_version;
    std::string last_installed_version;
    int64_t last_install_ms = 0;
  };

  void WorkerCheck();
  void WorkerDownload();
  void SetState(State s, const std::string& error = "");
  void Notify();
  bool StartWorker(void (UpdateService::*fn)());
  void LoadCacheLocked();
  void SaveCacheLocked();
  static bool ReadFileIfSmall(const std::string& path, std::string* out);

  SettingsService* settings_;
  BridgeEvents* events_;
  UpdateConfig cfg_;

  std::mutex mu_;
  State state_ = State::kIdle;
  std::string error_;
  Available available_;
  Cache cache_;
  std::string snoozed_version_;   // in-session "Remind me later"
  int64_t received_ = 0;
  int64_t total_ = 0;
  std::string package_path_;
  std::string apply_log_path_;

  std::atomic<bool> cancel_{false};
  std::atomic<bool> busy_{false};
  std::thread worker_;
};

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_UPDATE_SERVICE_H_
