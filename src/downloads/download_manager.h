// ODRYSS - Download manager.
//
// Tracks CEF download items, persists metadata in SQLite, exposes a list to
// the UI, and provides pause/resume/cancel/retry. Downloaded files are never
// executed automatically (SECURITY.md).
#ifndef ODRYSS_DOWNLOADS_DOWNLOAD_MANAGER_H_
#define ODRYSS_DOWNLOADS_DOWNLOAD_MANAGER_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "include/cef_download_handler.h"
#include "include/cef_download_item.h"

namespace odr {

class Database;
class SettingsService;

class DownloadManager {
 public:
  enum class State { kInProgress = 0, kDone = 1, kCanceled = 2, kFailed = 3 };

  struct Item {
    int64_t db_id = 0;
    uint32_t cef_id = 0;
    std::string url;
    std::string target_path;
    std::string mime;
    int64_t received_bytes = 0;
    int64_t total_bytes = -1;
    State state = State::kInProgress;
    int64_t started_ms = 0;
    int64_t completed_ms = 0;
    uint64_t last_event_ms = 0;  // Event throttle.
  };

  explicit DownloadManager(Database* db, SettingsService* settings);

  /// CefDownloadHandler hooks (called on the UI thread).
  void OnBeforeDownload(CefRefPtr<CefDownloadItem> item,
                        const CefString& suggested_name,
                        CefRefPtr<CefBeforeDownloadCallback> callback);
  void OnDownloadUpdated(CefRefPtr<CefDownloadItem> item,
                         CefRefPtr<CefDownloadItemCallback> callback);

  /// Called when the owning browser closes so orphaned callbacks can be
  /// released while CEF keeps the download running.
  void ReleaseCallbacks();

  // UI operations.
  std::vector<Item> List(int limit = 100) const;
  bool Pause(int64_t db_id);
  bool Resume(int64_t db_id);
  bool Cancel(int64_t db_id);
  /// Re-requests the URL by opening it in a tab (server re-sends the file).
  void SetRetryHandler(std::function<void(const std::string& url)> handler);
  bool Retry(int64_t db_id);
  bool RemoveFromList(int64_t db_id);
  bool OpenContainingFolder(int64_t db_id) const;

  std::string DownloadDir() const;

 private:
  struct Runtime {
    CefRefPtr<CefDownloadItemCallback> callback;
  };

  Item* FindByCefId(uint32_t cef_id);
  Item* FindByDbId(int64_t db_id);
  void Persist(const Item& item);
  void InsertItem(Item& item);

  Database* db_;
  SettingsService* settings_;
  std::map<uint32_t, Runtime> runtime_;
  std::vector<Item> items_;
  std::function<void(const std::string& url)> retry_handler_;
};

}  // namespace odr

#endif  // ODRYSS_DOWNLOADS_DOWNLOAD_MANAGER_H_
