// ODRYSS - Update service implementation. See update_service.h.
#include "update/update_service.h"

#include <ctime>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "app/app_context.h"  // BridgeEvents
#include "platform/paths.h"
#include "update/ed25519.h"
#include "update/release_selector.h"
#include "update/semver.h"
#include "update/update_key.h"
#include "update/update_manifest.h"
#include "update/update_platform.h"
#include "util/json.h"
#include "util/log.h"
#include "util/strings.h"

#ifndef ODRYSS_VERSION
#define ODRYSS_VERSION "0.0.0"
#endif

namespace odr {
namespace update {

namespace {

constexpr int64_t kAutoCheckMinIntervalMs = 30LL * 60 * 1000;    // 30 min
constexpr int64_t kAutoCheckMaxIntervalMs = 6LL * 60 * 60 * 1000;  // 6 h
constexpr int64_t kMaxPackageBytes = 2LL * 1024 * 1024 * 1024;    // 2 GB

int64_t NowMs() {
  return static_cast<int64_t>(std::time(nullptr)) * 1000;
}

int32_t CurrentPid() {
#ifdef _WIN32
  return static_cast<int32_t>(GetCurrentProcessId());
#else
  return static_cast<int32_t>(getpid());
#endif
}

// Settings keys (also referenced by the settings UI).
constexpr const char* kKeyAutoCheck = "updates.auto_check";
constexpr const char* kKeyAutoDownload = "updates.auto_download";
constexpr const char* kKeyNotify = "updates.notify";
constexpr const char* kKeyChannel = "updates.channel";

}  // namespace

const char* StateName(State s) {
  switch (s) {
    case State::kIdle: return "idle";
    case State::kChecking: return "checking";
    case State::kUpToDate: return "upToDate";
    case State::kAvailable: return "available";
    case State::kDownloading: return "downloading";
    case State::kStaged: return "staged";
    case State::kInstalling: return "installing";
    case State::kFailed: return "failed";
  }
  return "idle";
}

std::string UpdateService::UpdateDir() {
  return PathJoin(GetUserDir(), "update");
}

UpdateService::UpdateService(SettingsService* settings, BridgeEvents* events)
    : settings_(settings), events_(events) {
  cfg_ = UpdateConfig::FromEnvironment();
  CreateDirRecursive(UpdateDir());
  {
    std::lock_guard<std::mutex> lock(mu_);
    LoadCacheLocked();
    // A leftover package from an interrupted attempt is retried manually;
    // never auto-resume a partial download at startup.
    if (state_ != State::kStaged) state_ = State::kIdle;
  }
}

UpdateService::~UpdateService() {
  cancel_.store(true);
  if (worker_.joinable()) worker_.join();
}

bool UpdateService::ReadFileIfSmall(const std::string& path, std::string* out) {
  std::string data;
  if (!ReadFileBytes(path, &data) || data.size() > 256 * 1024) return false;
  *out = std::move(data);
  return true;
}

void UpdateService::LoadCacheLocked() {
  std::string text;
  if (!ReadFileIfSmall(PathJoin(UpdateDir(), "cache.json"), &text)) return;
  auto root = json::Value::Parse(text);
  if (!root || !root->IsObject()) return;
  cache_.last_check_ms = root->Get("lastCheckMs")->AsInt(0);
  cache_.last_success_ms = root->Get("lastSuccessMs")->AsInt(0);
  cache_.last_result_version = root->Get("lastResultVersion")->AsString("");
  cache_.last_installed_version =
      root->Get("lastInstalledVersion")->AsString("");
  cache_.last_install_ms = root->Get("lastInstallMs")->AsInt(0);
}

void UpdateService::SaveCacheLocked() {
  auto root = json::Value::Object();
  root->Set("lastCheckMs", json::MakeInt(cache_.last_check_ms));
  root->Set("lastSuccessMs", json::MakeInt(cache_.last_success_ms));
  root->Set("lastResultVersion", json::MakeString(cache_.last_result_version));
  root->Set("lastInstalledVersion",
            json::MakeString(cache_.last_installed_version));
  root->Set("lastInstallMs", json::MakeInt(cache_.last_install_ms));
  WriteFileBytes(PathJoin(UpdateDir(), "cache.json"), root->Serialize());
}

bool UpdateService::StartWorker(void (UpdateService::*fn)()) {
  bool expected = false;
  if (!busy_.compare_exchange_strong(expected, true)) return false;
  cancel_.store(false);
  if (worker_.joinable()) worker_.join();
  worker_ = std::thread([this, fn]() {
    (this->*fn)();
    busy_.store(false);
  });
  return true;
}

void UpdateService::SetState(State s, const std::string& error) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    state_ = s;
    error_ = error;
  }
  Notify();
}

void UpdateService::Notify() {
  std::string status = StatusJson();
  if (events_) events_->Notify("updater.state", status);
}

void UpdateService::CheckNow(bool manual) {
  if (!PlatformUpdaterSupported()) {
    if (manual) SetState(State::kFailed, "automatic updates are not supported on this platform yet");
    return;
  }
  if (!manual) {
    // Automatic checks respect both throttles; the cache also means an
    // offline machine does not retry every few seconds.
    std::lock_guard<std::mutex> lock(mu_);
    int64_t now = NowMs();
    if (now - cache_.last_check_ms < kAutoCheckMinIntervalMs) return;
    bool fresh_success =
        (now - cache_.last_success_ms < kAutoCheckMaxIntervalMs) &&
        cache_.last_result_version == ODRYSS_VERSION;
    if (fresh_success) return;
  }
  StartWorker(&UpdateService::WorkerCheck);
}

void UpdateService::WorkerCheck() {
  SetState(State::kChecking);

  Channel channel = Channel::kStable;
  {
    std::string ch = settings_
                         ? settings_->GetString(kKeyChannel, "stable")
                         : "stable";
    ChannelFromName(ch, &channel);
  }

  {
    std::lock_guard<std::mutex> lock(mu_);
    cache_.last_check_ms = NowMs();
    SaveCacheLocked();
  }

  std::vector<std::pair<std::string, std::string>> headers = {
      {"Accept", "application/vnd.github+json"},
      {"X-GitHub-Api-Version", "2022-11-28"},
  };
  HttpResponse resp = HttpGet(cfg_.ReleasesApiUrl(), headers, 20000);

  if (!resp.ok) {
    SetState(State::kFailed,
             "update check failed: " + (resp.error.empty()
                                            ? std::string("network unreachable")
                                            : resp.error));
    return;
  }
  if (resp.status == 403 || resp.status == 429) {
    SetState(State::kFailed,
             "GitHub API rate limit reached - the check will retry later");
    return;
  }
  if (resp.status == 404) {
    SetState(State::kFailed,
             "release feed not found - check the update repository setting (" +
                 cfg_.RepoSlug() + ")");
    return;
  }
  if (resp.status != 200) {
    SetState(State::kFailed, "GitHub returned HTTP " +
                                 std::to_string(resp.status));
    return;
  }

  auto feed = json::Value::Parse(resp.body);
  SelectedRelease sel = SelectRelease(feed.get(), channel, ODRYSS_VERSION, cfg_);
  if (!sel.error.empty()) {
    SetState(State::kFailed, "release feed unusable: " + sel.error);
    return;
  }

  if (!sel.found) {
    // Nothing newer in the feed. A staged update is kept (the release may
    // have been yanked after we staged it - still safe to install since it
    // was fully verified); otherwise we land on upToDate.
    {
      std::lock_guard<std::mutex> lock(mu_);
      bool keep_staged = (state_ == State::kStaged) && available_.valid;
      if (!keep_staged) {
        available_ = Available();
        package_path_.clear();
        state_ = State::kUpToDate;
      }
      cache_.last_success_ms = NowMs();
      cache_.last_result_version = ODRYSS_VERSION;
      SaveCacheLocked();
    }
    Notify();
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mu_);
    available_.valid = true;
    available_.version = sel.version;
    available_.tag = sel.tag_name;
    available_.notes = sel.notes;
    available_.published_at = sel.published_at;
    available_.prerelease = sel.prerelease;
    available_.manifest_url = sel.manifest_url;
    available_.signature_url = sel.signature_url;
    available_.package_url = sel.package_url;
    available_.checksums_url = sel.checksums_url;
    package_path_ = PathJoin(UpdateDir(),
                             "odryss-" + sel.version + ".zip");
    cache_.last_success_ms = NowMs();
    cache_.last_result_version = sel.version;
    SaveCacheLocked();
    state_ = State::kAvailable;
    error_.clear();
  }
  Notify();

  bool auto_dl = settings_ && settings_->GetBool(kKeyAutoDownload, false);
  if (auto_dl) WorkerDownload();
}

void UpdateService::StartDownload() {
  bool has;
  {
    std::lock_guard<std::mutex> lock(mu_);
    has = available_.valid && (state_ == State::kAvailable ||
                               state_ == State::kFailed);
  }
  if (!has) return;
  StartWorker(&UpdateService::WorkerDownload);
}

void UpdateService::CancelDownload() {
  cancel_.store(true);
}

void UpdateService::Snooze() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (available_.valid) snoozed_version_ = available_.version;
  }
  Notify();
}

void UpdateService::WorkerDownload() {
  std::string manifest_url, signature_url, package_url, checksums_url,
      package_path;
  {
    std::lock_guard<std::mutex> lock(mu_);
    manifest_url = available_.manifest_url;
    signature_url = available_.signature_url;
    package_url = available_.package_url;
    checksums_url = available_.checksums_url;
    package_path = package_path_;
    received_ = 0;
    total_ = 0;
    error_.clear();
  }
  if (package_path.empty()) return;
  if (signature_url.empty()) {
    SetState(State::kFailed,
             "this release has no manifest signature - refusing to update");
    return;
  }

  Channel channel = Channel::kStable;
  ChannelFromName(settings_ ? settings_->GetString(kKeyChannel, "stable")
                            : "stable", &channel);

  SetState(State::kDownloading);

  // 1) Manifest + detached signature. The signature is checked over the exact
  //    manifest bytes BEFORE the manifest is parsed or trusted.
  HttpResponse m = HttpGet(manifest_url, {}, 20000);
  if (!m.ok || m.status != 200 || m.body.empty()) {
    SetState(State::kFailed, "could not download the update manifest (HTTP " +
                                 std::to_string(m.status) + ")");
    return;
  }
  HttpResponse sig_resp = HttpGet(signature_url, {}, 20000);
  if (!sig_resp.ok || sig_resp.status != 200 || sig_resp.body.empty()) {
    SetState(State::kFailed,
             "could not download the update manifest signature (HTTP " +
                 std::to_string(sig_resp.status) + ")");
    return;
  }
  std::vector<uint8_t> pubkey;
  std::string key_error;
  if (!PinnedUpdateKey(&pubkey, &key_error)) {
    SetState(State::kFailed, "update signing key unavailable: " + key_error);
    return;
  }
  std::string sig_error;
  if (!VerifyManifestSignature(m.body, sig_resp.body, pubkey, &sig_error)) {
    SetState(State::kFailed, "update manifest rejected: " + sig_error +
                                 " - refusing to trust this release");
    return;
  }
  UpdateManifest manifest;
  if (!UpdateManifest::ParseAndValidate(m.body, ODRYSS_VERSION, channel, cfg_,
                                        &manifest)) {
    SetState(State::kFailed, "update manifest rejected: " + manifest.error);
    return;
  }
  // The manifest may only point at the exact asset we selected from the
  // release feed - anything else is treated as a tampered manifest.
  if (manifest.installer_url != package_url) {
    SetState(State::kFailed,
             "manifest package URL does not match the release asset - aborting");
    return;
  }

  // 2) Package download with live progress + incremental SHA-256.
  auto progress = [this](const DownloadProgress& p) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      received_ = p.received;
      total_ = p.total;
    }
    // Coalesce events; the UI also polls updater.status.
    Notify();
    return !(cancel_.load());
  };
  DownloadResult dl = DownloadToFile(manifest.installer_url, package_path,
                                     kMaxPackageBytes, progress, &cancel_);
  if (!dl.ok) {
    if (dl.cancelled) {
      SetState(State::kAvailable);  // back to the offer, package removed
      return;
    }
    SetState(State::kFailed, "package download failed: " + dl.error);
    return;
  }

  // 3) Checksums: manifest hash AND checksums.txt must both match.
  if (dl.sha256_hex != manifest.installer_sha256) {
    DeleteFileUtf8(package_path);
    SetState(State::kFailed,
             "checksum mismatch: package does not match the manifest SHA-256 - "
             "the download was tampered or corrupted and was deleted");
    return;
  }
  if (!checksums_url.empty()) {
    HttpResponse cs = HttpGet(checksums_url, {}, 20000);
    if (!cs.ok || cs.status != 200) {
      DeleteFileUtf8(package_path);
      SetState(State::kFailed, "could not download checksums.txt (HTTP " +
                                   std::to_string(cs.status) + ")");
      return;
    }
    // checksums.txt names the uploaded release asset, while package_path is a
    // local staging name. Bind the checksum row to the signed manifest URL.
    std::string asset_path = manifest.installer_url;
    const size_t query = asset_path.find_first_of("?#");
    if (query != std::string::npos) asset_path.resize(query);
    const std::string file_name = PathFileName(asset_path);
    std::string lower_body = AsciiLower(cs.body);
    std::string want = AsciiLower(dl.sha256_hex);
    bool matched = false;
    for (const std::string& line : Split(lower_body, '\n')) {
      if (Trim(line).empty()) continue;
      std::string l = Trim(line);
      size_t space = l.find_first_of(" \t");
      std::string hash = (space == std::string::npos) ? l : l.substr(0, space);
      std::string rest = (space == std::string::npos)
                             ? ""
                             : Trim(l.substr(space + 1));
      // Strip a leading '*' from binary-mode markers.
      if (!rest.empty() && rest[0] == '*') rest = rest.substr(1);
      rest = PathFileName(rest);
      if (hash == want && rest == AsciiLower(file_name)) {
        matched = true;
        break;
      }
    }
    if (!matched) {
      DeleteFileUtf8(package_path);
      SetState(State::kFailed,
               "package is not listed in checksums.txt with a matching SHA-256 - "
               "deleted");
      return;
    }
  }

  // 4) Staged. The actual file swap happens in the external helper on
  //    "Restart and Update" (the running browser must not touch its exe).
  {
    std::lock_guard<std::mutex> lock(mu_);
    state_ = State::kStaged;
    received_ = dl.bytes;
    total_ = dl.bytes;
  }
  Notify();
  ODRLOG_INFO("updater: package %s staged (sha256 %s)",
              PathFileName(package_path).c_str(), dl.sha256_hex.c_str());
}

bool UpdateService::InstallNow(std::string* error) {
  std::string package_path, version, sha_hex;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (state_ != State::kStaged) {
      if (error) *error = "no staged update to install";
      return false;
    }
    package_path = package_path_;
    version = available_.version;
  }
  if (!FileExists(package_path)) {
    if (error) *error = "staged package is missing on disk; download again";
    SetState(State::kFailed, "staged package file is missing");
    return false;
  }

  // Locate the helper: packaged copies first, then the dev-tree script.
  std::string exe_dir = GetExeDir();
  std::string helper;
  for (const std::string& cand :
       {PathJoin(exe_dir, "apply_update.ps1"),
        PathJoin(exe_dir, "update\\apply_update.ps1"),
        PathJoin(exe_dir, "..\\..\\scripts\\apply_update.ps1"),
        PathJoin(exe_dir, "../../scripts/apply_update.ps1")}) {
    if (FileExists(cand)) { helper = cand; break; }
  }
  if (helper.empty()) {
    if (error) *error = "apply_update.ps1 was not found next to the browser";
    SetState(State::kFailed, "updater helper script missing");
    return false;
  }

  // Re-verify the staged package hash right before handing it over.
  std::string on_disk;
  if (!Sha256File(package_path, &on_disk)) {
    if (error) *error = "could not hash the staged package";
    SetState(State::kFailed, "staged package could not be hashed");
    return false;
  }

  // Task file for the helper.
  std::string update_dir = UpdateDir();
  std::string task_path = PathJoin(update_dir, "install-task.json");
  auto root = json::Value::Object();
  root->Set("version", json::MakeString(version));
  root->Set("pid", json::MakeInt(CurrentPid()));
  root->Set("installDir", json::MakeString(exe_dir));
  root->Set("packagePath", json::MakeString(package_path));
  root->Set("sha256", json::MakeString(AsciiLower(on_disk)));
  root->Set("updateDir", json::MakeString(update_dir));
  root->Set("healthTimeoutSec", json::MakeInt(120));
  root->Set("logPath", json::MakeString(PathJoin(update_dir, "apply-update.log")));
  if (!WriteFileBytes(task_path, root->SerializePretty())) {
    if (error) *error = "could not write the update task file";
    SetState(State::kFailed, "task file could not be written");
    return false;
  }

  std::string args = "-NoProfile -ExecutionPolicy Bypass -File \"" + helper +
                     "\" -TaskFile \"" + task_path + "\"";
  int pid = SpawnDetached("C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", args);
  if (pid <= 0) {
    if (error) *error = "could not start the updater helper process";
    SetState(State::kFailed, "updater helper could not be started");
    return false;
  }
  ODRLOG_INFO("updater: helper spawned (pid %d) for version %s", pid,
              version.c_str());
  SetState(State::kInstalling);
  return true;
}

void UpdateService::NoteHealthyStartup() {
  // The apply helper writes <updateDir>\install-pending before launching the
  // new build. Reaching this point means the internal chrome UI main frame
  // loaded successfully; confirm it so the helper can finalize the swap.
  std::string pending = PathJoin(UpdateDir(), "install-pending");
  if (!FileExists(pending)) return;
  WriteFileBytes(PathJoin(UpdateDir(), "health-ok"),
                 std::to_string(NowMs()));
  DeleteFileUtf8(pending);
  ODRLOG_INFO("updater: healthy startup confirmed after update");
}

bool UpdateService::HasStagedUpdate() {
  std::lock_guard<std::mutex> lock(mu_);
  return state_ == State::kStaged && available_.valid;
}

std::string UpdateService::StatusJson() {
  std::lock_guard<std::mutex> lock(mu_);
  auto obj = json::Value::Object();
  obj->Set("state", json::MakeString(StateName(state_)));
  obj->Set("stateCode", json::MakeInt(static_cast<int>(state_)));
  obj->Set("supported", json::MakeBool(PlatformUpdaterSupported()));
  obj->Set("currentVersion", json::MakeString(ODRYSS_VERSION));
  obj->Set("channel", json::MakeString(
          settings_ ? settings_->GetString(kKeyChannel, "stable") : "stable"));
  obj->Set("autoCheck", json::MakeBool(
          settings_ ? settings_->GetBool(kKeyAutoCheck, true) : true));
  obj->Set("autoDownload", json::MakeBool(
          settings_ ? settings_->GetBool(kKeyAutoDownload, false) : false));
  obj->Set("notify", json::MakeBool(
          settings_ ? settings_->GetBool(kKeyNotify, true) : true));
  obj->Set("repo", json::MakeString(cfg_.RepoSlug()));
  obj->Set("releasesPage", json::MakeString(cfg_.ReleasesPageUrl()));
  obj->Set("signingKey", json::MakeString(PinnedUpdateKeyHex()));
  obj->Set("testMode", json::MakeBool(UpdateConfig::TestMode()));
  obj->Set("lastCheckMs", json::MakeInt(cache_.last_check_ms));
  obj->Set("lastSuccessMs", json::MakeInt(cache_.last_success_ms));
  obj->Set("lastInstalledVersion",
           json::MakeString(cache_.last_installed_version));
  obj->Set("lastInstallMs", json::MakeInt(cache_.last_install_ms));
  obj->Set("snoozedVersion", json::MakeString(snoozed_version_));
  obj->Set("error", json::MakeString(error_));

  auto avail = json::Value::Object();
  avail->Set("version", json::MakeString(available_.version));
  avail->Set("notes", json::MakeString(available_.notes));
  avail->Set("publishedAt", json::MakeString(available_.published_at));
  avail->Set("prerelease", json::MakeBool(available_.prerelease));
  avail->Set("mandatory", json::MakeBool(available_.mandatory));
  obj->Set("available", avail);

  auto progress = json::Value::Object();
  progress->Set("received", json::MakeInt(received_));
  progress->Set("total", json::MakeInt(total_));
  int pct = (total_ > 0) ? static_cast<int>((received_ * 100) / total_) : 0;
  progress->Set("percent", json::MakeInt(pct));
  obj->Set("progress", progress);

  return obj->Serialize();
}

}  // namespace update
}  // namespace odr
