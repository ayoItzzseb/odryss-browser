// ODRYSS - Download manager implementation.
#include "downloads/download_manager.h"

#include <ctime>
#include <functional>
#include <thread>

#if defined(_WIN32)
#include <shellapi.h>
#include <windows.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#include "app/app_context.h"
#include "platform/paths.h"
#include "settings/settings_service.h"
#include "storage/database.h"
#include "util/json.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {

int64_t NowMs() {
  return static_cast<int64_t>(std::time(nullptr)) * 1000;
}

std::string SanitizeFileName(const std::string& name) {
  std::string out;
  out.reserve(name.size());
  for (char c : name) {
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
        c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 0x20) {
      out.push_back('_');
    } else {
      out.push_back(c);
    }
  }
  std::string trimmed = Trim(out);
  return trimmed.empty() ? "download" : trimmed;
}

}  // namespace

DownloadManager::DownloadManager(Database* db, SettingsService* settings)
    : db_(db), settings_(settings) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "SELECT id, guid, url, target_path, total_bytes, received_bytes, state, "
      "mime, started_ms, completed_ms FROM downloads ORDER BY started_ms DESC "
      "LIMIT 200");
  while (stmt.Step() == 100) {
    Item item;
    item.db_id = stmt.ColumnInt(0);
    item.cef_id = 0;
    item.url = stmt.ColumnText(2);
    item.target_path = stmt.ColumnText(3);
    item.total_bytes = stmt.ColumnInt(4);
    item.received_bytes = stmt.ColumnInt(5);
    item.state = static_cast<State>(stmt.ColumnInt(6));
    item.mime = stmt.ColumnText(7);
    item.started_ms = stmt.ColumnInt(8);
    item.completed_ms = stmt.ColumnInt(9);
    items_.push_back(item);
  }
}

DownloadManager::Item* DownloadManager::FindByCefId(uint32_t cef_id) {
  for (auto& item : items_) {
    if (item.cef_id == cef_id) return &item;
  }
  return nullptr;
}

DownloadManager::Item* DownloadManager::FindByDbId(int64_t db_id) {
  for (auto& item : items_) {
    if (item.db_id == db_id) return &item;
  }
  return nullptr;
}

void DownloadManager::InsertItem(Item& item) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "INSERT INTO downloads(guid, url, target_path, total_bytes, "
      "received_bytes, state, mime, started_ms) VALUES(?,?,?,?,?,?,?,?)");
  stmt.Bind(1, std::to_string(item.cef_id));
  stmt.Bind(2, item.url);
  stmt.Bind(3, item.target_path);
  stmt.Bind(4, item.total_bytes);
  stmt.Bind(5, item.received_bytes);
  stmt.Bind(6, static_cast<int64_t>(item.state));
  stmt.Bind(7, item.mime);
  stmt.Bind(8, item.started_ms);
  stmt.Step();
  item.db_id = db_->QueryInt("SELECT last_insert_rowid()");
}

void DownloadManager::Persist(const Item& item) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "UPDATE downloads SET total_bytes=?, received_bytes=?, state=?, "
      "completed_ms=? WHERE id=?");
  stmt.Bind(1, item.total_bytes);
  stmt.Bind(2, item.received_bytes);
  stmt.Bind(3, static_cast<int64_t>(item.state));
  stmt.Bind(4, item.completed_ms);
  stmt.Bind(5, item.db_id);
  stmt.Step();
}

void DownloadManager::OnBeforeDownload(
    CefRefPtr<CefDownloadItem> item,
    const CefString& suggested_name,
    CefRefPtr<CefBeforeDownloadCallback> callback) {
  Item record;
  record.cef_id = item->GetId();
  record.url = item->GetURL().ToString();
  record.mime = item->GetMimeType().ToString();
  record.started_ms = NowMs();

  std::string dir = DownloadDir();
  if (dir.empty()) dir = GetDefaultDownloadDir();
  if (dir.empty()) dir = GetUserDir();
  CreateDirRecursive(dir);
  std::string file_name = SanitizeFileName(suggested_name.ToString());
  std::string target = PathJoin(dir, file_name);
  bool ask_where = settings_ ? settings_->GetBool(SettingsService::kDownloadAskWhere, false)
                             : false;
  if (!ask_where) {
    target = MakeUniquePath(target);  // Never silently overwrite.
  }
  record.target_path = target;

  InsertItem(record);
  items_.push_back(record);

  // |ask_where| makes CEF show the native save dialog (overwrite-safe).
  callback->Continue(record.target_path, ask_where);
}

void DownloadManager::OnDownloadUpdated(
    CefRefPtr<CefDownloadItem> item,
    CefRefPtr<CefDownloadItemCallback> callback) {
  Item* record = FindByCefId(item->GetId());
  if (!record) return;

  // Keep the callback so pause/resume/cancel work later.
  runtime_[item->GetId()].callback = callback;

  record->received_bytes = item->GetReceivedBytes();
  record->total_bytes = item->GetTotalBytes();

  bool finished = item->IsComplete();
  bool canceled = item->IsCanceled();
  if (finished) {
    record->state = State::kDone;
    record->completed_ms = NowMs();
  } else if (canceled) {
    record->state = State::kCanceled;
    record->completed_ms = NowMs();
  }

  uint64_t now = static_cast<uint64_t>(NowMs());
  bool throttle_ok = now - record->last_event_ms >= 250;
  if (throttle_ok || finished || canceled) {
    record->last_event_ms = now;
    auto ev = json::Value::Object();
    ev->Set("id", json::MakeInt(record->db_id));
    ev->Set("url", json::MakeString(record->url));
    ev->Set("path", json::MakeString(record->target_path));
    ev->Set("received", json::MakeInt(record->received_bytes));
    ev->Set("total", json::MakeInt(record->total_bytes));
    ev->Set("state", json::MakeInt(static_cast<int>(record->state)));
    if (finished) {
      ev->Set("fileName", json::MakeString(PathFileName(record->target_path)));
    }
    AppContext::instance().events().Notify("downloads.progress", ev->Serialize());
  }

  if (finished && record->state == State::kDone) {
    Persist(*record);
  } else if (canceled) {
    Persist(*record);
  }
}

void DownloadManager::ReleaseCallbacks() {
  runtime_.clear();
}

std::vector<DownloadManager::Item> DownloadManager::List(int limit) const {
  if (items_.size() <= static_cast<size_t>(limit)) return items_;
  return std::vector<Item>(items_.end() - limit, items_.end());
}

bool DownloadManager::Pause(int64_t db_id) {
  Item* item = FindByDbId(db_id);
  if (!item || item->state != State::kInProgress) return false;
  auto it = runtime_.find(item->cef_id);
  if (it == runtime_.end() || !it->second.callback) return false;
  it->second.callback->Pause();
  return true;
}

bool DownloadManager::Resume(int64_t db_id) {
  Item* item = FindByDbId(db_id);
  if (!item || item->state != State::kInProgress) return false;
  auto it = runtime_.find(item->cef_id);
  if (it == runtime_.end() || !it->second.callback) return false;
  it->second.callback->Resume();
  return true;
}

bool DownloadManager::Cancel(int64_t db_id) {
  Item* item = FindByDbId(db_id);
  if (!item || item->state != State::kInProgress) return false;
  auto it = runtime_.find(item->cef_id);
  if (it != runtime_.end() && it->second.callback) {
    it->second.callback->Cancel();
  }
  item->state = State::kCanceled;
  item->completed_ms = NowMs();
  Persist(*item);
  return true;
}

void DownloadManager::SetRetryHandler(
    std::function<void(const std::string& url)> handler) {
  retry_handler_ = std::move(handler);
}

bool DownloadManager::Retry(int64_t db_id) {
  Item* item = FindByDbId(db_id);
  if (!item || item->url.empty()) return false;
  if (retry_handler_) {
    retry_handler_(item->url);
    return true;
  }
  return false;
}

bool DownloadManager::RemoveFromList(int64_t db_id) {
  Item* item = FindByDbId(db_id);
  if (!item) return false;
  if (item->state == State::kInProgress) Cancel(db_id);
  for (auto it = items_.begin(); it != items_.end(); ++it) {
    if (it->db_id == db_id) {
      items_.erase(it);
      break;
    }
  }
  if (db_) {
    auto stmt = db_->Prepare("DELETE FROM downloads WHERE id=?");
    stmt.Bind(1, db_id);
    stmt.Step();
  }
  return true;
}

bool DownloadManager::OpenContainingFolder(int64_t db_id) const {
  const Item* item = nullptr;
  for (const auto& it : items_) {
    if (it.db_id == db_id) {
      item = &it;
      break;
    }
  }
  if (!item || item->target_path.empty()) return false;
#if defined(_WIN32)
  std::string cmd = "/select,\"" + item->target_path + "\"";
  HINSTANCE result = ShellExecuteA(nullptr, "open", "explorer.exe", cmd.c_str(),
                                   nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<intptr_t>(result) > 32;
#else
  std::string dir = item->target_path;
  size_t pos = dir.find_last_of('/');
  if (pos == std::string::npos) {
    dir = ".";
  } else if (pos == 0) {
    dir = "/";
  } else {
    dir = dir.substr(0, pos);
  }
  char* const arguments[] = {const_cast<char*>("xdg-open"), dir.data(), nullptr};
  pid_t child = -1;
  const int result = posix_spawnp(&child, "xdg-open", nullptr, nullptr,
                                  arguments, environ);
  if (result != 0) return false;
  try {
    std::thread([child] {
      int status = 0;
      while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
      }
    }).detach();
  } catch (...) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
  }
  return true;
#endif
}

std::string DownloadManager::DownloadDir() const {
  return settings_ ? settings_->GetString(SettingsService::kDownloadDir, "")
                   : std::string();
}

}  // namespace odr
