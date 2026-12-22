// ODRYSS - Tab manager implementation.
#include "tabs/tab_manager.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "app/app_context.h"
#include "storage/database.h"
#include "settings/settings_service.h"
#include "util/json.h"

namespace odr {

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

/// Percent-encodes a value for use inside a query string.
std::string url_escape_path(const std::string& value) {
  std::string out;
  out.reserve(value.size() * 2);
  for (char c : value) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(c);
    } else {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned char>(c));
      out += buf;
    }
  }
  return out;
}

}  // namespace

TabManager::TabManager(int64_t window_slot, bool is_private_window)
    : window_slot_(window_slot), is_private_window_(is_private_window) {}

void TabManager::SetViewFactory(ViewFactory factory) {
  view_factory_ = std::move(factory);
}

void TabManager::SetEventFn(EventFn fn) {
  event_fn_ = std::move(fn);
}

void TabManager::SetRequestContext(CefRefPtr<CefRequestContext> context) {
  request_context_ = context;
}

int64_t TabManager::NextTabId() { return next_id_++; }

TabManager::Slot* TabManager::FindSlot(int64_t tab_id) {
  for (auto& slot : slots_) {
    if (slot.id == tab_id) return &slot;
  }
  return nullptr;
}

Tab* TabManager::Find(int64_t tab_id) {
  Slot* slot = FindSlot(tab_id);
  return slot ? slot->tab.get() : nullptr;
}

std::vector<Tab*> TabManager::Tabs() {
  std::vector<Tab*> out;
  for (auto& slot : slots_) out.push_back(slot.tab.get());
  return out;
}

size_t TabManager::Count() const { return slots_.size(); }

std::string TabManager::TabJson(const Slot& slot) const {
  auto obj = json::Value::Object();
  obj->Set("id", json::MakeInt(slot.id));
  obj->Set("url", json::MakeString(slot.tab->url));
  obj->Set("title", json::MakeString(slot.tab->title));
  obj->Set("faviconPath", json::MakeString(slot.tab->favicon_path));
  obj->Set("pinned", json::MakeBool(slot.tab->pinned));
  obj->Set("loading", json::MakeBool(slot.tab->loading));
  obj->Set("progress", json::MakeInt(slot.tab->load_progress));
  obj->Set("audio", json::MakeBool(slot.tab->audio_playing));
  obj->Set("sleeping", json::MakeBool(slot.tab->state == TabState::kSleeping));
  obj->Set("active", json::MakeBool(slot.id == active_id_));
  obj->Set("canBack", json::MakeBool(slot.tab->can_go_back));
  obj->Set("canForward", json::MakeBool(slot.tab->can_go_forward));
  return obj->Serialize();
}

void TabManager::BroadcastTabEvent(const std::string& name, const Slot& slot) {
  if (event_fn_) {
    event_fn_(name, "{\"tab\":" + TabJson(slot) + "}");
  }
}

void TabManager::BroadcastTabList() {
  if (!event_fn_) return;
  auto arr = json::Value::Array();
  for (const auto& slot : slots_) {
    auto item = json::Value::Parse(TabJson(slot));
    if (item) arr->Push(item);
  }
  event_fn_("tabs.list", arr->Serialize());
}

Tab* TabManager::CreateTab(const std::string& url, bool activate, bool pinned,
                           const std::string& title) {
  Slot slot;
  slot.id = NextTabId();
  slot.tab = std::make_unique<Tab>();
  slot.tab->id = slot.id;
  slot.tab->window_slot = window_slot_;
  slot.tab->url = url;
  slot.tab->title = title.empty() ? (url.empty() ? "New tab" : url) : title;
  slot.tab->pinned = pinned;
  slot.tab->is_private = is_private_window_;
  slot.tab->load_progress = -1;

  if (!view_factory_) return nullptr;
  slot.view = view_factory_(slot.tab.get(), url, request_context_);
  if (!slot.view) return nullptr;

  slots_.push_back(std::move(slot));
  if (activate) {
    ActivateTab(slot.id);
  }
  BroadcastTabList();
  PersistSession();
  return Find(slots_.back().id);
}

void TabManager::CloseTab(int64_t tab_id, bool force) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;

  // Remember for reopen (not for internal pages).
  if (slot->tab->ever_loaded && !slot->tab->is_private) {
    ClosedTab closed;
    closed.url = slot->tab->url;
    closed.title = slot->tab->title;
    closed.pinned = slot->tab->pinned;
    closed_tabs_.push_back(closed);
    if (closed_tabs_.size() > 25) closed_tabs_.pop_front();
  }

  bool was_active = (tab_id == active_id_);
  slot->tab->state = TabState::kClosing;
  slot->closing_for_sleep = false;
  slot->wake_after_sleep = false;

  if (slot->browser) {
    // OnTabBrowserClosed finishes removal once CEF confirms.
    slot->browser->GetHost()->CloseBrowser(force);
  } else {
    OnTabBrowserClosed(tab_id);
  }

  if (was_active && !slots_.empty()) {
    // Activate a neighbor after removal completes; picked in OnTabBrowserClosed.
  }
}

void TabManager::CloseAllTabs() {
  // Copy ids: CloseTab mutates slots_ via OnTabBrowserClosed for dead views.
  std::vector<int64_t> ids;
  for (auto& slot : slots_) ids.push_back(slot.id);
  for (int64_t id : ids) CloseTab(id, true);
}

void TabManager::ActivateTab(int64_t tab_id) {
  Slot* target = FindSlot(tab_id);
  if (!target) return;

  if (target->tab->state == TabState::kSleeping) {
    WakeTab(tab_id);
  }

  active_id_ = tab_id;
  // Visibility handled by the window via factory-side hook; we simply fire
  // the event and let MainWindow reposition/activate views.
  if (event_fn_) {
    event_fn_("tabs.activated", "{\"id\":" + std::to_string(tab_id) + "}");
  }
  BroadcastTabList();
  PersistSession();
  Slot* active = FindSlot(tab_id);
  if (active && active->view) {
    active->view->RequestFocus();
  }
}

Tab* TabManager::ActiveTab() {
  return Find(active_id_);
}

bool TabManager::AutoSleepEnabled() const {
  return AppContext::TryInstance() &&
         AppContext::instance().settings()->GetBool(
             SettingsService::kTabSleepEnabled, true);
}

int64_t TabManager::AutoSleepTimeoutMs() const {
  if (!AppContext::TryInstance()) return 0;
  int minutes = AppContext::instance().settings()->GetInt(
      SettingsService::kTabSleepMinutes, 60);
  return minutes <= 0 ? 0 : static_cast<int64_t>(minutes) * 60000;
}

bool TabManager::SleepTab(int64_t tab_id) {
  Slot* slot = FindSlot(tab_id);
  if (!slot || slot->tab->SleepProtected() ||
      slot->tab->state == TabState::kClosing ||
      slot->tab->state == TabState::kSleeping) return false;
  // Retain URL/title; drop the browser. State changes when CEF confirms close.
  slot->tab->state = TabState::kSleeping;
  slot->closing_for_sleep = true;
  if (slot->browser) {
    slot->browser->GetHost()->CloseBrowser(true);
  }
  if (event_fn_) {
    event_fn_("tabs.slept", "{\"id\":" + std::to_string(tab_id) + "}");
  }
  BroadcastTabList();
  PersistSession();
  return true;
}

bool TabManager::WakeTab(int64_t tab_id) {
  Slot* slot = FindSlot(tab_id);
  if (!slot || slot->tab->state != TabState::kSleeping) return false;
  if (slot->closing_for_sleep) {
    slot->wake_after_sleep = true;
    return true;
  }
  if (!view_factory_) return false;
  std::string url = slot->tab->url;
  slot->tab->state = TabState::kNormal;
  slot->view = view_factory_(slot->tab.get(), url, request_context_);
  if (!slot->view) {
    slot->tab->state = TabState::kSleeping;
    return false;
  }
  BroadcastTabList();
  return slot->view != nullptr;
}

void TabManager::EvaluateAutoSleep() {
  int64_t timeout = AutoSleepTimeoutMs();
  if (timeout <= 0) return;
  int64_t now = NowMs();
  std::vector<int64_t> to_sleep;
  for (auto& slot : slots_) {
    if (slot.id == active_id_) continue;
    if (!slot.tab->SleepProtected() && slot.browser) {
      // Idle tracking: last title/url change approximates activity; CEF has
      // no per-browser last-activity API, so we sleep tabs that have not
      // been active since the timeout. ever_loaded guard avoids sleeping
      // brand-new tabs that never painted.
      if (slot.tab->ever_loaded &&
          now - slot.tab->updated_ms_hint > timeout) {
        to_sleep.push_back(slot.id);
      }
    }
  }
  for (int64_t id : to_sleep) {
    SleepTab(id);
  }
}

bool TabManager::PinTab(int64_t tab_id, bool pinned) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return false;
  slot->tab->pinned = pinned;
  BroadcastTabList();
  PersistSession();
  return true;
}

bool TabManager::DuplicateTab(int64_t tab_id) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return false;
  Tab* created = CreateTab(slot->tab->url, false, slot->tab->pinned,
                           slot->tab->title);
  return created != nullptr;
}

bool TabManager::ReorderTab(int64_t tab_id, int new_position) {
  auto it = std::find_if(slots_.begin(), slots_.end(),
                         [tab_id](const Slot& s) { return s.id == tab_id; });
  if (it == slots_.end()) return false;
  if (new_position < 0 ||
      new_position >= static_cast<int>(slots_.size())) {
    new_position = static_cast<int>(slots_.size()) - 1;
  }
  Slot moved = std::move(*it);
  slots_.erase(it);
  slots_.insert(slots_.begin() + new_position, std::move(moved));
  BroadcastTabList();
  PersistSession();
  return true;
}

bool TabManager::ReopenClosedTab() {
  if (closed_tabs_.empty()) return false;
  ClosedTab closed = closed_tabs_.back();
  closed_tabs_.pop_back();
  Tab* tab = CreateTab(closed.url, true, closed.pinned, closed.title);
  return tab != nullptr;
}

void TabManager::SetExcludedFromSleep(int64_t tab_id, bool excluded) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  slot->tab->excluded_from_sleep = excluded;
  BroadcastTabList();
}

void TabManager::OnTabBrowserReady(int64_t tab_id,
                                   CefRefPtr<CefBrowserView> view,
                                   CefRefPtr<CefBrowser> browser) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) {
    if (browser) browser->GetHost()->CloseBrowser(true);
    return;
  }
  slot->view = view;
  slot->browser = browser;
  if (slot->closing_for_sleep && browser) {
    browser->GetHost()->CloseBrowser(true);
  }
}

void TabManager::OnTabBrowserClosed(int64_t tab_id) {
  auto it = std::find_if(slots_.begin(), slots_.end(),
                         [tab_id](const Slot& s) { return s.id == tab_id; });
  if (it != slots_.end() && it->closing_for_sleep) {
    const bool wake_after_sleep = it->wake_after_sleep;
    it->browser = nullptr;
    it->view = nullptr;
    it->closing_for_sleep = false;
    it->wake_after_sleep = false;
    it->tab->state = wake_after_sleep ? TabState::kNormal : TabState::kSleeping;
    if (wake_after_sleep && view_factory_) {
      it->view = view_factory_(it->tab.get(), it->tab->url, request_context_);
      if (!it->view) it->tab->state = TabState::kSleeping;
    }
    BroadcastTabList();
    PersistSession();
    return;
  }
  bool was_active = tab_id == active_id_;
  int removed_index = static_cast<int>(it - slots_.begin());
  if (it != slots_.end()) {
    slots_.erase(it);
  }
  if (was_active) {
    active_id_ = 0;
    if (!slots_.empty()) {
      int idx = removed_index >= static_cast<int>(slots_.size())
                    ? static_cast<int>(slots_.size()) - 1
                    : removed_index;
      ActivateTab(slots_[idx].id);
    }
  }
  BroadcastTabList();
  PersistSession();
}

void TabManager::OnTabTitleChanged(int64_t tab_id, const std::string& title) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  slot->tab->title = title;
  slot->tab->updated_ms_hint = NowMs();
  BroadcastTabEvent("tabs.title", *slot);
  PersistSession();
}

void TabManager::OnTabUrlChanged(int64_t tab_id, const std::string& url) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  if (AppContext::TryInstance()) {
    slot->tab->url = AppContext::instance().CanonicalTabUrl(url);
  } else {
    slot->tab->url = url;
  }
  slot->tab->updated_ms_hint = NowMs();
  BroadcastTabEvent("tabs.url", *slot);
  PersistSession();
}

void TabManager::OnTabFavicon(int64_t tab_id, const std::string& favicon_url) {
  Slot* slot = FindSlot(tab_id);
  if (!slot || favicon_url.empty()) return;
  slot->tab->favicon_url = favicon_url;
  BroadcastTabEvent("tabs.favicon", *slot);
}

void TabManager::OnTabLoadingState(int64_t tab_id, bool loading, bool can_back,
                                   bool can_forward) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  slot->tab->loading = loading;
  slot->tab->can_go_back = can_back;
  slot->tab->can_go_forward = can_forward;
  if (loading) {
    slot->tab->ever_loaded = true;
  }
  BroadcastTabEvent("tabs.loading", *slot);
}

void TabManager::OnTabAudioState(int64_t tab_id, bool playing) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  slot->tab->audio_playing = playing;
  BroadcastTabEvent("tabs.audio", *slot);
}

void TabManager::OnTabLoadProgress(int64_t tab_id, int progress) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  slot->tab->load_progress = progress;
  BroadcastTabEvent("tabs.progress", *slot);
}

void TabManager::OnTabLoadError(int64_t tab_id, const std::string& failed_url,
                                int error_code,
                                const std::string& error_text) {
  Slot* slot = FindSlot(tab_id);
  if (!slot) return;
  // Show the branded error page for main-frame failures.
  std::string escaped_url = url_escape_path(failed_url);
  std::string escaped_text = url_escape_path(error_text);
  std::string error_url =
      AppContext::instance().InternalPageUrl("error") +
      "?code=" + std::to_string(error_code) + "&desc=" + escaped_text +
      "&url=" + escaped_url;
  slot->tab->url = failed_url;
  if (slot->browser) {
    slot->browser->GetMainFrame()->LoadURL(error_url);
  }
  BroadcastTabEvent("tabs.error", *slot);
}

void TabManager::PersistSession() {
  // Window teardown destroys the browsers after CanClose() saved the real
  // session; those removals must not erase it.
  if (suppress_persist_) return;
  if (!AppContext::TryInstance()) return;
  Database* db = AppContext::instance().db();
  if (!db || is_private_window_) return;
  auto clear = db->Prepare("DELETE FROM session_tabs WHERE window_slot=?");
  clear.Bind(1, window_slot_);
  clear.Step();
  int position = 0;
  for (const auto& slot : slots_) {
    auto stmt = db->Prepare(
        "INSERT INTO session_tabs(window_slot, position, tab_id, url, title, "
        "pinned, active, is_private) VALUES(?,?,?,?,?,?,?,?)");
    stmt.Bind(1, window_slot_);
    stmt.Bind(2, static_cast<int64_t>(position++));
    stmt.Bind(3, slot.id);
    stmt.Bind(4, slot.tab->url);
    stmt.Bind(5, slot.tab->title);
    stmt.Bind(6, slot.tab->pinned ? static_cast<int64_t>(1) : static_cast<int64_t>(0));
    stmt.Bind(7, slot.id == active_id_ ? static_cast<int64_t>(1) : static_cast<int64_t>(0));
    stmt.Bind(8, is_private_window_ ? static_cast<int64_t>(1) : static_cast<int64_t>(0));
    stmt.Step();
  }
}

int TabManager::RestoreSession(bool restore_enabled) {
  if (!restore_enabled || !AppContext::TryInstance()) return 0;
  Database* db = AppContext::instance().db();
  if (!db) return 0;
  struct SavedTab {
    std::string url;
    std::string title;
    bool pinned = false;
    bool active = false;
  };
  std::vector<SavedTab> saved_tabs;
  {
    auto stmt = db->Prepare(
        "SELECT url, title, pinned, active FROM session_tabs "
        "WHERE window_slot=? ORDER BY position ASC");
    stmt.Bind(1, window_slot_);
    while (stmt.Step() == 100) {
      SavedTab saved;
      saved.url = stmt.ColumnText(0);
      saved.title = stmt.ColumnText(1);
      saved.pinned = stmt.ColumnInt(2) != 0;
      saved.active = stmt.ColumnInt(3) != 0;
      if (!saved.url.empty()) saved_tabs.push_back(std::move(saved));
    }
  }
  int restored = 0;
  int64_t active_tab_id = 0;
  for (const SavedTab& saved : saved_tabs) {
    Tab* tab = CreateTab(saved.url, true, saved.pinned, saved.title);
    if (tab) {
      ++restored;
      if (saved.active) active_tab_id = tab->id;
    }
  }
  if (active_tab_id > 0) {
    ActivateTab(active_tab_id);
  }
  return restored;
}

std::string TabManager::FaviconPathFor(const std::string& host) {
  if (!AppContext::TryInstance()) return "";
  Database* db = AppContext::instance().db();
  if (!db) return "";
  auto stmt = db->Prepare("SELECT path FROM favicons WHERE host=?");
  stmt.Bind(1, host);
  if (stmt.Step() == 100) return stmt.ColumnText(0);
  return "";
}

CefRefPtr<CefCookieManager> TabManager::request_context_for_cookies() const {
  return request_context_ ? request_context_->GetCookieManager(nullptr)
                          : nullptr;
}

}  // namespace odr
