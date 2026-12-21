// ODRYSS - Application context: owns all browser-process services.
//
// Created once in the main process before CefInitialize; render subprocesses
// never create it. Access via AppContext::instance().
#ifndef ODRYSS_APP_APP_CONTEXT_H_
#define ODRYSS_APP_APP_CONTEXT_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace odr {

class Database;
class SettingsService;
class BookmarkService;
class HistoryService;
class DownloadManager;
class PermissionsService;
class PrivacyEngine;
class ExtensionManager;
class WindowManager;
class HttpServer;
class SignalService;
namespace update {
class UpdateService;
}  // namespace update

/// Pushes named JSON events to every open chrome UI surface.
class BridgeEvents {
 public:
  using Sink = std::function<void(const std::string&)>;

  /// WindowManager registers a sink per process lifetime.
  void SetSink(Sink sink);
  /// Serializes |name| + |json_payload| into an odryss event and broadcasts.
  void Notify(const std::string& name, const std::string& json_payload);

 private:
  std::mutex mutex_;
  Sink sink_;
};

/// Cold/warm startup stage timestamps for the diagnostics page.
struct StartupTimings {
  int64_t process_start_ms = 0;
  int64_t cef_init_end_ms = 0;
  int64_t first_window_ms = 0;
  int64_t chrome_ui_loaded_ms = 0;
};

class AppContext {
 public:
  /// Creates the singleton (browser process only). Returns false when the
  /// profile directories cannot be created.
  static bool Create();
  static void Destroy();
  static AppContext* TryInstance();
  static AppContext& instance();

  AppContext(const AppContext&) = delete;
  AppContext& operator=(const AppContext&) = delete;
  ~AppContext() = default;

  Database* db() { return db_.get(); }
  SettingsService* settings() { return settings_.get(); }
  BookmarkService* bookmarks() { return bookmarks_.get(); }
  HistoryService* history() { return history_.get(); }
  DownloadManager* downloads() { return downloads_.get(); }
  PermissionsService* permissions() { return permissions_.get(); }
  PrivacyEngine* privacy() { return privacy_.get(); }
  ExtensionManager* extensions() { return extensions_.get(); }
  update::UpdateService* updates() { return updates_.get(); }
  WindowManager* windows() { return window_manager_.get(); }
  SignalService* signal() { return signal_.get(); }

  BridgeEvents& events() { return events_; }
  StartupTimings& timings() { return timings_; }

  /// Set once at startup when the previous run ended without a clean
  /// shutdown (see platform/crash_handler.h). The first chrome UI that asks
  /// takes the notice, so the recovery toast is shown exactly once.
  void SetCrashRestoreNotice(bool value) { crash_restore_notice_ = value; }
  bool TakeCrashRestoreNotice() {
    bool value = crash_restore_notice_;
    crash_restore_notice_ = false;
    return value;
  }

  /// Base URL of the embedded UI server (http://127.0.0.1:<port>).
  std::string ui_base_url() const;
  /// Full URL of an internal page, e.g. InternalPageUrl("start").
  std::string InternalPageUrl(const std::string& page) const;
  /// True for internal UI pages (odrss:// scheme or the embedded UI server).
  bool IsInternalUiUrl(const std::string& url) const;
  /// Maps a URL to the one actually loaded by CEF. Internal odrss:// URLs are
  /// rewritten to the embedded UI server (CEF's Chrome bootstrap renders
  /// custom-scheme responses as source text, not HTML). Everything else,
  /// including already-mapped loopback URLs, passes through unchanged.
  std::string ResolveLoadUrl(const std::string& url) const;
  /// Canonical form stored on tabs/history: loopback URLs under the embedded
  /// UI server are folded back to their odrss:// address so the omnibox,
  /// session store, and history never expose the ephemeral port.
  std::string CanonicalTabUrl(const std::string& url) const;

  std::string version() const { return version_; }
  std::string ui_dir() const;
  std::string filters_dir() const;
  std::string profile_dir() const;
  std::string extensions_dir() const;
  std::string favicons_dir() const;

  /// Loads settings-driven environment (filter lists, history retention).
  /// Called after CefInitialize on a background task.
  void LoadBackgroundData();

 private:
  AppContext() = default;

  static AppContext* instance_;
  bool initialized_ = false;
  std::string version_;

  std::unique_ptr<Database> db_;
  std::unique_ptr<SettingsService> settings_;
  std::unique_ptr<BookmarkService> bookmarks_;
  std::unique_ptr<HistoryService> history_;
  std::unique_ptr<DownloadManager> downloads_;
  std::unique_ptr<PermissionsService> permissions_;
  std::unique_ptr<PrivacyEngine> privacy_;
  std::unique_ptr<ExtensionManager> extensions_;
  std::unique_ptr<update::UpdateService> updates_;
  std::unique_ptr<WindowManager> window_manager_;
  std::unique_ptr<SignalService> signal_;
  std::unique_ptr<HttpServer> http_server_;
  BridgeEvents events_;
  StartupTimings timings_;
  bool crash_restore_notice_ = false;
};

}  // namespace odr

#endif  // ODRYSS_APP_APP_CONTEXT_H_
