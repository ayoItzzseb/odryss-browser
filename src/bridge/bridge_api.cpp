// ODRYSS - Bridge API implementation. See bridge_api.h for the contract.
#include "bridge/bridge_api.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

#include "app/app_context.h"
#include "cef/main_window.h"
#include "cef/window_manager.h"
#include "bookmarks/bookmark_service.h"
#include "downloads/download_manager.h"
#include "extensions/extension_manager.h"
#include "history/history_service.h"
#include "messaging/signal_service.h"
#include "include/cef_cookie.h"
#include "include/cef_urlrequest.h"
#include "include/cef_version.h"
#include "navigation/search_engines.h"
#include "navigation/url_utils.h"
#include "navigation/zoom_utils.h"
#include "platform/crash_handler.h"
#include "platform/paths.h"
#include "platform/process_stats.h"
#include "privacy/permissions_service.h"
#include "privacy/privacy_engine.h"
#include "settings/settings_service.h"
#include "update/update_service.h"
#include "util/json.h"
#include "util/cef_task_util.h"
#include "util/log.h"

namespace odr {

namespace {

std::string Err(const std::string& message) {
  auto obj = json::Value::Object();
  obj->Set("error", json::MakeString(message));
  return obj->Serialize();
}

json::ValuePtr Params(const json::ValuePtr& p) {
  return (p && p->IsObject()) ? p : json::Value::Object();
}

/// Suggest endpoint fetcher (async CefURLRequest; CORS does not apply).
class SuggestRequestClient : public CefURLRequestClient {
 public:
  SuggestRequestClient(BridgeApi::ReplyFn reply) : reply_(std::move(reply)) {}
  ~SuggestRequestClient() override {
    if (reply_) reply_(false, Err("suggestion request failed"));
  }

  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    auto done = std::move(reply_);
    reply_ = nullptr;
    if (!done) return;
    if (request->GetRequestStatus() != UR_SUCCESS) {
      done(false, Err("suggestion endpoint unreachable"));
      return;
    }
    auto parsed = json::Value::Parse(buffer_);
    auto out = json::Value::Array();
    if (parsed) {
      // Firefox format: ["query", ["a","b",...]]
      auto list = parsed->Size() > 1 ? parsed->At(1) : json::Value::Null();
      if (list->IsArray()) {
        for (size_t i = 0; i < list->Size() && i < 8; ++i) {
          std::string s = list->At(i)->AsString("");
          if (!s.empty()) out->Push(json::MakeString(s));
        }
      }
    }
    done(true, out->Serialize());
  }

  void OnDownloadData(CefRefPtr<CefURLRequest> request, const void* data,
                      size_t data_length) override {
    if (buffer_.size() + data_length <= 256 * 1024) {
      buffer_.append(static_cast<const char*>(data), data_length);
    }
  }

  bool GetAuthCredentials(bool is_proxy, const CefString& host, int port,
                          const CefString& realm, const CefString& scheme,
                          CefRefPtr<CefAuthCallback> callback) override {
    return false;
  }
  void OnUploadProgress(CefRefPtr<CefURLRequest> request, int64_t sent,
                        int64_t total) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest> request, int64_t current,
                          int64_t total) override {}

 private:
  BridgeApi::ReplyFn reply_;
  std::string buffer_;
  IMPLEMENT_REFCOUNTING(SuggestRequestClient);
};

// ---- helpers ----

json::ValuePtr DownloadToJson(const DownloadManager::Item& item) {
  auto obj = json::Value::Object();
  obj->Set("id", json::MakeInt(item.db_id));
  obj->Set("url", json::MakeString(item.url));
  obj->Set("path", json::MakeString(item.target_path));
  obj->Set("mime", json::MakeString(item.mime));
  obj->Set("received", json::MakeInt(item.received_bytes));
  obj->Set("total", json::MakeInt(item.total_bytes));
  obj->Set("state", json::MakeInt(static_cast<int>(item.state)));
  obj->Set("started", json::MakeInt(item.started_ms));
  obj->Set("completed", json::MakeInt(item.completed_ms));
  return obj;
}

json::ValuePtr HistoryToJson(const HistoryService::Entry& e) {
  auto obj = json::Value::Object();
  obj->Set("url", json::MakeString(e.url));
  obj->Set("title", json::MakeString(e.title));
  obj->Set("visits", json::MakeInt(e.visit_count));
  obj->Set("lastVisit", json::MakeInt(e.last_visit_ms));
  return obj;
}

/// Schemes the UI may open in a tab. chrome://gpu is the single browser
/// page exposed (Diagnostics > GPU shortcut).
bool IsTabUrlAllowed(const std::string& raw) {
  std::string u;
  u.reserve(raw.size());
  for (char c : raw) {
    // Browsers strip leading whitespace/control chars before parsing a scheme.
    if (u.empty() && static_cast<unsigned char>(c) <= 0x20) continue;
    u.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  auto starts = [&](const char* p) { return u.rfind(p, 0) == 0; };
  if (starts("http://") || starts("https://") || starts("odrss://") ||
      starts("file://") || starts("about:blank")) {
    return true;
  }
  if (starts("view-source:")) {
    return u.rfind("view-source:http://", 0) == 0 ||
           u.rfind("view-source:https://", 0) == 0;
  }
  return u == "chrome://gpu" || u == "chrome://gpu/";
}

bool IsSignalToken(const std::string& value, std::size_t limit,
                   bool allow_base64) {
  if (value.empty() || value.size() > limit) return false;
  for (unsigned char c : value) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '_' ||
        (allow_base64 && (c == '/' || c == '=' || c == '.'))) {
      continue;
    }
    return false;
  }
  return true;
}

}  // namespace

void BridgeApi::Dispatch(ClientHandler::Role role, MainWindow* source_window,
                         const std::string& method, json::ValuePtr params_raw,
                         ReplyFn reply) {
  if (!AppContext::TryInstance()) {
    reply(false, Err("browser not ready"));
    return;
  }
  AppContext& ctx = AppContext::instance();
  auto params = Params(params_raw);

  WindowManager* wm = ctx.windows();
  // Act on the window that hosts the calling chrome surface. FocusedWindow()
  // returns the newest window, so it targets the wrong one as soon as more
  // than one window is open (dragging window A moved window B).
  MainWindow* win =
      source_window ? source_window : (wm ? wm->FocusedWindow() : nullptr);
  TabManager* tabs = win ? win->tabs() : nullptr;

  // ---------------- window ----------------
  if (method == "window.minimize" && win) {
    win->MinimizeWindow();
    reply(true, "{}");
    return;
  }
  if (method == "window.toggleMaximize" && win) {
    win->ToggleMaximize();
    reply(true, "{}");
    return;
  }
  if (method == "window.close" && win) {
    win->CloseWindow();
    reply(true, "{}");
    return;
  }
  if (method == "window.beginDrag" && win) {
    win->BeginDrag();
    reply(true, "{}");
    return;
  }
  if (method == "window.newWindow") {
    bool priv = params->Get("private")->AsBool(false);
    wm->CreateMainWindow(ctx.InternalPageUrl("start"), priv, false);
    reply(true, "{}");
    return;
  }
  if (method == "telegram.toggle" && win) {
    const bool visible = !win->telegram_panel_visible();
    if (!win->SetTelegramPanelVisible(visible)) {
      reply(false, Err("Telegram panel is unavailable in private windows"));
      return;
    }
    reply(true, std::string("{\"visible\":") +
                    (visible ? "true}" : "false}"));
    return;
  }

  // ---------------- Signal (internal ODRYSS page only) ----------------
  if (method == "signal.status") {
    auto status = json::Value::Object();
    status->Set("available", json::MakeBool(ctx.signal()->available()));
    status->Set("running", json::MakeBool(ctx.signal()->running()));
    reply(true, status->Serialize());
    return;
  }
  if (method == "signal.start") {
    if (!ctx.signal()->Start()) {
      reply(false, Err("signal-cli is not available or could not be started"));
      return;
    }
    reply(true, "{\"running\":true}");
    return;
  }
  if (method == "signal.stop") {
    ctx.signal()->Stop();
    reply(true, "{}");
    return;
  }
  if (method == "signal.takeMessages") {
    const int64_t limit = std::clamp<int64_t>(
        params->Get("limit")->AsInt(100), 1, 100);
    reply(true, ctx.signal()->TakeMessages(static_cast<std::size_t>(limit))
                    ->Serialize());
    return;
  }
  if (method == "signal.call") {
    const std::string rpc_method = params->Get("method")->AsString("");
    auto rpc_params = json::Value::Object();
    const std::string account = params->Get("account")->AsString("");
    if (!account.empty() && !IsSignalToken(account, 128, false)) {
      reply(false, Err("invalid Signal account identifier"));
      return;
    }
    if (rpc_method == "listAccounts" || rpc_method == "startLink") {
      // These methods intentionally receive no caller-controlled fields.
    } else if (rpc_method == "finishLink") {
      const std::string uri = params->Get("deviceLinkUri")->AsString("");
      if (uri.size() < 16 || uri.size() > 8192 ||
          uri.rfind("sgnl://linkdevice?", 0) != 0) {
        reply(false, Err("invalid Signal pairing URI"));
        return;
      }
      rpc_params->Set("deviceLinkUri", json::MakeString(uri));
      rpc_params->Set("deviceName", json::MakeString("ODRYSS"));
    } else if (rpc_method == "listContacts" || rpc_method == "listGroups") {
      if (!account.empty()) rpc_params->Set("account", json::MakeString(account));
    } else if (rpc_method == "send") {
      const std::string text = params->Get("message")->AsString("");
      const std::string group_id = params->Get("groupId")->AsString("");
      const std::string recipient = params->Get("recipient")->AsString("");
      if (text.empty() || text.size() > 4000) {
        reply(false, Err("message must contain 1 to 4000 characters"));
        return;
      }
      if (!group_id.empty()) {
        if (!IsSignalToken(group_id, 1024, true)) {
          reply(false, Err("invalid Signal group identifier"));
          return;
        }
        rpc_params->Set("groupId", json::MakeString(group_id));
      } else {
        if (!IsSignalToken(recipient, 128, false)) {
          reply(false, Err("invalid Signal recipient"));
          return;
        }
        auto recipients = json::Value::Array();
        recipients->Push(json::MakeString(recipient));
        rpc_params->Set("recipient", recipients);
      }
      rpc_params->Set("message", json::MakeString(text));
      if (!account.empty()) rpc_params->Set("account", json::MakeString(account));
    } else {
      reply(false, Err("unsupported Signal command"));
      return;
    }
    const bool sent = ctx.signal()->Request(
        rpc_method, rpc_params,
        [reply](bool ok, const std::string& response) mutable {
          PostToUIThread([reply, ok, response]() mutable {
            reply(ok, response);
          });
        });
    if (!sent) reply(false, Err("Signal service is not running"));
    return;
  }

  // ---------------- tabs ----------------
  if (method == "tabs.create" && tabs) {
    std::string url = params->Get("url")->AsString("");
    if (url.empty()) url = ctx.InternalPageUrl("start");
    bool background = params->Get("background")->AsBool(false);
    bool pinned = params->Get("pinned")->AsBool(false);
    // Only internal pages or http(s)/file/view-source URLs are accepted from
    // the UI: bookmark and history entries are website-controlled data and
    // must never open javascript:, data: or other executable schemes.
    if (!IsTabUrlAllowed(url)) {
      reply(false, Err("url scheme not allowed"));
      return;
    }
    Tab* tab = tabs->CreateTab(url, !background, pinned);
    reply(true, tab ? "{\"id\":" + std::to_string(tab->id) + "}" : Err("tab failed"));
    return;
  }
  if (method == "tabs.close" && tabs) {
    tabs->CloseTab(params->Get("id")->AsInt(tabs->ActiveTabId()));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.activate" && tabs) {
    tabs->ActivateTab(params->Get("id")->AsInt(0));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.reorder" && tabs) {
    tabs->ReorderTab(params->Get("id")->AsInt(0),
                     static_cast<int>(params->Get("pos")->AsInt(0)));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.pin" && tabs) {
    tabs->PinTab(params->Get("id")->AsInt(0),
                 params->Get("pinned")->AsBool(true));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.duplicate" && tabs) {
    tabs->DuplicateTab(params->Get("id")->AsInt(tabs->ActiveTabId()));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.sleep" && tabs) {
    tabs->SleepTab(params->Get("id")->AsInt(0));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.wake" && tabs) {
    tabs->WakeTab(params->Get("id")->AsInt(0));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.reopenClosed" && tabs) {
    reply(tabs->ReopenClosedTab() ? true : true, "{}");
    return;
  }
  if (method == "tabs.excludeSleep" && tabs) {
    tabs->SetExcludedFromSleep(params->Get("id")->AsInt(0),
                               params->Get("excluded")->AsBool(true));
    reply(true, "{}");
    return;
  }
  if (method == "tabs.list" && tabs) {
    // The chrome UI receives the authoritative list via events; echo here
    // for pages that need it (e.g. diagnostics).
    auto arr = json::Value::Array();
    for (Tab* t : tabs->Tabs()) {
      auto obj = json::Value::Object();
      obj->Set("id", json::MakeInt(t->id));
      obj->Set("url", json::MakeString(t->url));
      obj->Set("title", json::MakeString(t->title));
      obj->Set("state", json::MakeInt(static_cast<int>(t->state)));
      obj->Set("pinned", json::MakeBool(t->pinned));
      // Same shape as the tabs.list event so the chrome UI can seed itself
      // without guessing which tab is active from the tab state.
      obj->Set("faviconPath", json::MakeString(t->favicon_path));
      obj->Set("loading", json::MakeBool(t->loading));
      obj->Set("progress", json::MakeInt(t->load_progress));
      obj->Set("audio", json::MakeBool(t->audio_playing));
      obj->Set("sleeping", json::MakeBool(t->state == TabState::kSleeping));
      obj->Set("active", json::MakeBool(t->id == tabs->ActiveTabId()));
      obj->Set("canBack", json::MakeBool(t->can_go_back));
      obj->Set("canForward", json::MakeBool(t->can_go_forward));
      arr->Push(obj);
    }
    reply(true, arr->Serialize());
    return;
  }

  // ---------------- navigation ----------------
  if (tabs) {
    CefRefPtr<CefBrowser> content_browser;
    Tab* active = tabs->ActiveTab();
    if (active && win) {
      content_browser = win->TabBrowser(active->id);
    }
    if (method == "nav.back") {
      if (content_browser) content_browser->GoBack();
      reply(true, "{}");
      return;
    }
    if (method == "nav.forward") {
      if (content_browser) content_browser->GoForward();
      reply(true, "{}");
      return;
    }
    if (method == "nav.reload") {
      if (content_browser) content_browser->Reload();
      reply(true, "{}");
      return;
    }
    if (method == "nav.stop") {
      if (content_browser) content_browser->StopLoad();
      reply(true, "{}");
      return;
    }
    if (method == "nav.home") {
      tabs->CreateTab(ctx.InternalPageUrl("start"), true, false);
      reply(true, "{}");
      return;
    }
    if (method == "nav.omnibox") {
      std::string text = params->Get("text")->AsString("");
      std::string engine = ctx.settings()->GetString(
          SettingsService::kDefaultSearch, DefaultSearchEngineId());
      const SearchEngine* engine_ptr = FindSearchEngine(engine);
      std::string template_url =
          engine_ptr ? engine_ptr->search : "https://www.google.com/search?q=%s";
      auto classified = ClassifyInput(text, template_url);
      if (!classified.url.empty()) {
        // Internal odrss:// targets must load through the embedded UI server;
        // CEF's Chrome bootstrap renders custom schemes as source text.
        std::string load_url = ctx.ResolveLoadUrl(classified.url);
        if (content_browser) {
          content_browser->GetMainFrame()->LoadURL(load_url);
        } else {
          tabs->CreateTab(load_url, true, false);
        }
        reply(true, "{}");
      } else {
        reply(false, Err("could not build a navigation target"));
      }
      return;
    }
  }

  // ---------------- chrome UI surfaces ----------------
  // Omnibox suggestion popup (overlay BrowserView owned by the window).
  // The chrome page owns suggestion state; these methods only carry
  // show/hide/selection/pick across the bridge. All handlers run on the
  // browser UI thread (message router).
  if (method == "chrome.showSuggest" && win) {
    auto arr = params->Get("items");
    auto out = json::Value::Array();
    if (arr && arr->IsArray()) {
      for (size_t i = 0; i < arr->Size() && i < 10; ++i) {
        std::string s = arr->At(i)->AsString("");
        if (!s.empty()) out->Push(json::MakeString(s));
      }
    }
    CefRect rect(params->Get("x")->AsInt(0), params->Get("y")->AsInt(0),
                 params->Get("w")->AsInt(0), params->Get("h")->AsInt(0));
    win->ShowSuggestPopup(out->Serialize(), rect,
                          params->Get("sel")->AsInt(-1));
    reply(true, "{}");
    return;
  }
  if (method == "chrome.hideSuggest" && win) {
    win->HideSuggestPopup();
    reply(true, "{}");
    return;
  }
  if (method == "chrome.suggestSel" && win) {
    win->SelectSuggestItem(params->Get("sel")->AsInt(-1));
    reply(true, "{}");
    return;
  }
  if (method == "chrome.suggestPick" && win) {
    win->OnSuggestPick(params->Get("index")->AsInt(-1));
    reply(true, "{}");
    return;
  }
  if (method == "chrome.showMenu" && win) {
    auto arr = params->Get("items");
    auto out = json::Value::Array();
    if (arr && arr->IsArray()) {
      for (size_t i = 0; i < arr->Size() && i < 24; ++i) {
        auto it = arr->At(i);
        auto obj = json::Value::Object();
        if (it->Get("sep")->AsBool(false)) {
          obj->Set("sep", json::MakeBool(true));
        } else {
          obj->Set("id", json::MakeString(it->Get("id")->AsString("")));
          obj->Set("label", json::MakeString(it->Get("label")->AsString("")));
          obj->Set("accel", json::MakeString(it->Get("accel")->AsString("")));
        }
        out->Push(obj);
      }
    }
    CefRect rect(params->Get("x")->AsInt(0), params->Get("y")->AsInt(0),
                 params->Get("w")->AsInt(240), params->Get("h")->AsInt(0));
    win->ShowMenuPopup(out->Serialize(), rect);
    reply(true, "{}");
    return;
  }
  if (method == "chrome.hideMenu" && win) {
    win->HideMenuPopup();
    reply(true, "{}");
    return;
  }
  if (method == "chrome.menuPick" && win) {
    win->OnMenuPick(params->Get("id")->AsString(""));
    reply(true, "{}");
    return;
  }
  if (method == "chrome.suggestReady" && win) {
    // The overlay page finished loading; replay a pending render.
    win->OnSuggestPageReady();
    reply(true, "{}");
    return;
  }

  // ---------------- find in page + zoom ----------------
  if (method == "find.open" && win) {
    // The chrome page has already shown its find row; grow the strip so the
    // row is inside the visible BrowserView.
    win->SetFindBarVisible(true);
    reply(true, "{}");
    return;
  }
  if (method == "find.close" && win) {
    win->CloseFindBar();
    reply(true, "{}");
    return;
  }
  if (method == "find.query" && win) {
    std::string text = params->Get("text")->AsString("");
    if (text.size() > 512) text.resize(512);
    win->FindInActiveTab(text, params->Get("forward")->AsBool(true),
                         params->Get("findNext")->AsBool(false),
                         params->Get("matchCase")->AsBool(false));
    reply(true, "{}");
    return;
  }
  if (method == "find.stop" && win) {
    win->StopFindingInActiveTab(params->Get("clearSelection")->AsBool(true));
    reply(true, "{}");
    return;
  }
  if (method == "zoom.change" && win) {
    const int direction = static_cast<int>(params->Get("direction")->AsInt(0));
    win->ZoomActiveTab(direction > 0 ? 1 : (direction < 0 ? -1 : 0));
    reply(true, "{}");
    return;
  }
  if (method == "zoom.get" && win && tabs) {
    auto obj = json::Value::Object();
    Tab* active = tabs->ActiveTab();
    CefRefPtr<CefBrowser> content =
        active ? win->TabBrowser(active->id) : nullptr;
    int percent = kZoomDefaultPercent;
    if (content) {
      percent = ZoomPercentFromLevel(content->GetHost()->GetZoomLevel());
    }
    obj->Set("percent", json::MakeInt(percent));
    obj->Set("host", json::MakeString(active ? UrlHost(active->url) : ""));
    reply(true, obj->Serialize());
    return;
  }

  // ---------------- bookmarks ----------------
  auto* bookmarks = ctx.bookmarks();
  if (method == "bookmarks.tree") {
    reply(true, bookmarks->ExportJson());
    return;
  }
  if (method == "bookmarks.add") {
    int64_t parent = params->Get("parentId")->AsInt(BookmarkService::kBarId);
    auto node = bookmarks->Add(parent, params->Get("title")->AsString(""),
                               params->Get("url")->AsString(""));
    if (node) {
      AppContext::instance().events().Notify("bookmarks.changed", "{}");
      reply(true, "{\"id\":" + std::to_string(node->id) + "}");
    } else {
      reply(false, Err("invalid bookmark"));
    }
    return;
  }
  if (method == "bookmarks.addFolder") {
    auto node = bookmarks->AddFolder(params->Get("parentId")->AsInt(BookmarkService::kOtherId),
                                     params->Get("title")->AsString(""));
    if (node) {
      AppContext::instance().events().Notify("bookmarks.changed", "{}");
      reply(true, "{\"id\":" + std::to_string(node->id) + "}");
    } else {
      reply(false, Err("invalid folder"));
    }
    return;
  }
  if (method == "bookmarks.update") {
    reply(bookmarks->Update(params->Get("id")->AsInt(0),
                            params->Get("title")->AsString(""),
                            params->Get("url")->AsString(""))
              ? true
              : true,
          "{}");
    AppContext::instance().events().Notify("bookmarks.changed", "{}");
    return;
  }
  if (method == "bookmarks.remove") {
    reply(bookmarks->Remove(params->Get("id")->AsInt(0)) ? true : true, "{}");
    AppContext::instance().events().Notify("bookmarks.changed", "{}");
    return;
  }
  if (method == "bookmarks.move") {
    reply(bookmarks->Move(params->Get("id")->AsInt(0),
                          params->Get("parentId")->AsInt(0),
                          static_cast<int>(params->Get("pos")->AsInt(-1)))
              ? true
              : true,
          "{}");
    return;
  }
  if (method == "bookmarks.search") {
    auto arr = json::Value::Array();
    for (const auto& n :
         bookmarks->Search(params->Get("query")->AsString(""))) {
      auto obj = json::Value::Object();
      obj->Set("id", json::MakeInt(n->id));
      obj->Set("title", json::MakeString(n->title));
      obj->Set("url", json::MakeString(n->url));
      arr->Push(obj);
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "bookmarks.lookup") {
    auto node = bookmarks->FindByUrl(params->Get("url")->AsString(""));
    reply(true, node ? "{\"found\":true,\"id\":" + std::to_string(node->id) + "}"
                     : "{\"found\":false}");
    return;
  }
  if (method == "bookmarks.toggleCurrent") {
    if (!win) {
      reply(false, Err("no active window"));
      return;
    }
    Tab* active = tabs ? tabs->ActiveTab() : nullptr;
    if (!active || active->url.empty() || active->url.rfind("odrss://", 0) == 0) {
      reply(false, Err("nothing to bookmark"));
      return;
    }
    auto existing = bookmarks->FindByUrl(active->url);
    bool now_bookmarked = false;
    if (existing) {
      bookmarks->Remove(existing->id);
    } else {
      bookmarks->Add(BookmarkService::kBarId, active->title, active->url);
      now_bookmarked = true;
    }
    AppContext::instance().events().Notify("bookmarks.changed", "{}");
    reply(true, "{\"bookmarked\":" + std::string(now_bookmarked ? "true" : "false") + "}");
    return;
  }
  if (method == "bookmarks.import") {
    int imported = bookmarks->ImportJson(params->Get("json")->AsString(""));
    AppContext::instance().events().Notify("bookmarks.changed", "{}");
    reply(true, "{\"imported\":" + std::to_string(imported) + "}");
    return;
  }
  if (method == "bookmarks.recent") {
    auto arr = json::Value::Array();
    for (const auto& n :
         bookmarks->Recent(static_cast<size_t>(params->Get("limit")->AsInt(8)))) {
      auto obj = json::Value::Object();
      obj->Set("id", json::MakeInt(n->id));
      obj->Set("title", json::MakeString(n->title));
      obj->Set("url", json::MakeString(n->url));
      arr->Push(obj);
    }
    reply(true, arr->Serialize());
    return;
  }

  // ---------------- history ----------------
  auto* history = ctx.history();
  if (method == "history.search") {
    auto arr = json::Value::Array();
    for (const auto& e :
         history->Search(params->Get("query")->AsString(""))) {
      arr->Push(HistoryToJson(e));
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "history.recent") {
    auto arr = json::Value::Array();
    for (const auto& e :
         history->Recent(static_cast<int>(params->Get("limit")->AsInt(20)))) {
      arr->Push(HistoryToJson(e));
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "history.top") {
    auto arr = json::Value::Array();
    for (const auto& e :
         history->TopSites(static_cast<int>(params->Get("limit")->AsInt(8)))) {
      arr->Push(HistoryToJson(e));
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "history.remove") {
    reply(history->Remove(params->Get("url")->AsString("")) ? true : true, "{}");
    return;
  }
  if (method == "history.clear") {
    std::string range = params->Get("range")->AsString("all");
    int64_t window_ms = 0;
    if (range == "hour") window_ms = 3600000;
    else if (range == "day") window_ms = 86400000;
    else if (range == "week") window_ms = 7LL * 86400000;
    int removed = history->ClearRange(window_ms);
    reply(true, "{\"removed\":" + std::to_string(removed) + "}");
    return;
  }

  // ---------------- downloads ----------------
  auto* downloads = ctx.downloads();
  if (method == "downloads.list") {
    auto arr = json::Value::Array();
    for (const auto& item :
         downloads->List(static_cast<int>(params->Get("limit")->AsInt(100)))) {
      arr->Push(DownloadToJson(item));
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "downloads.pause") {
    reply(downloads->Pause(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }
  if (method == "downloads.resume") {
    reply(downloads->Resume(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }
  if (method == "downloads.cancel") {
    reply(downloads->Cancel(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }
  if (method == "downloads.remove") {
    reply(downloads->RemoveFromList(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }
  if (method == "downloads.openFolder") {
    reply(downloads->OpenContainingFolder(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }
  if (method == "downloads.retry") {
    reply(downloads->Retry(params->Get("id")->AsInt(0)) ? true : true, "{}");
    return;
  }

  // ---------------- settings ----------------
  auto* settings = ctx.settings();
  if (method == "settings.getAll") {
    auto obj = json::Value::Object();
    for (const auto& [key, value] : settings->GetAll()) {
      obj->Set(key, json::MakeString(value));
    }
    reply(true, obj->Serialize());
    return;
  }
  if (method == "settings.set") {
    std::string key = params->Get("key")->AsString("");
    std::string value = params->Get("value")->AsString("");
    if (key.empty()) {
      reply(false, Err("missing key"));
      return;
    }
    if (key == SettingsService::kUpdatesChannel && value != "stable" &&
        value != "beta") {
      reply(false, Err("update channel must be 'stable' or 'beta'"));
      return;
    }
    settings->SetString(key.c_str(), value);
    // Privacy engine enablement follows the setting immediately.
    if (key == SettingsService::kAdblockEnabled) {
      ctx.privacy()->set_enabled(value == "1");
    }
    AppContext::instance().events().Notify("settings.changed",
                                "{\"key\":\"" + key + "\"}");
    reply(true, "{}");
    return;
  }

  // ---------------- updater ----------------
  auto* updates = ctx.updates();
  if (method == "updater.status") {
    reply(true, updates ? updates->StatusJson() : "{}");
    return;
  }
  if (method == "updater.checkNow") {
    if (updates) updates->CheckNow(true);
    reply(true, "{}");
    return;
  }
  if (method == "updater.download") {
    if (updates) updates->StartDownload();
    reply(true, "{}");
    return;
  }
  if (method == "updater.cancelDownload") {
    if (updates) updates->CancelDownload();
    reply(true, "{}");
    return;
  }
  if (method == "updater.snooze") {
    if (updates) updates->Snooze();
    reply(true, "{}");
    return;
  }
  if (method == "updater.installNow") {
    std::string err;
    bool ok = updates && updates->InstallNow(&err);
    if (ok) {
      reply(true, "{}");
      // The detached helper waits for the browser to exit; close every
      // window gracefully (last-close also ends the process).
      if (wm) {
        for (MainWindow* w : wm->Windows()) w->CloseWindow();
      }
    } else {
      reply(false, Err(err.empty() ? "update installation failed" : err));
    }
    return;
  }

  // ---------------- session / crash recovery ----------------
  if (method == "session.takeCrashNotice") {
    const bool crashed = ctx.TakeCrashRestoreNotice();
    if (crashed) ODRLOG_INFO("crash: recovery notice shown to the chrome UI");
    auto obj = json::Value::Object();
    obj->Set("crashed", json::MakeBool(crashed));
    reply(true, obj->Serialize());
    return;
  }

  // ---------------- privacy ----------------
  auto* privacy = ctx.privacy();
  if (method == "privacy.status") {
    auto obj = json::Value::Object();
    obj->Set("enabled", json::MakeBool(privacy->enabled()));
    obj->Set("blockedToday", json::MakeInt(privacy->TotalBlocked()));
    obj->Set("hasRules", json::MakeBool(privacy->HasRules()));
    auto stats = privacy->FilterStats();
    auto st = json::Value::Object();
    st->Set("lines", json::MakeInt(static_cast<int64_t>(stats.lines)));
    st->Set("networkRules", json::MakeInt(static_cast<int64_t>(stats.network_rules)));
    st->Set("exceptions", json::MakeInt(static_cast<int64_t>(stats.exceptions)));
    st->Set("cosmetic", json::MakeInt(static_cast<int64_t>(stats.cosmetic_rules)));
    st->Set("unsupported", json::MakeInt(static_cast<int64_t>(stats.unsupported)));
    obj->Set("filterStats", st);
    auto allow = json::Value::Array();
    for (const auto& host : privacy->SiteAllowlist()) {
      allow->Push(json::MakeString(host));
    }
    obj->Set("allowlist", allow);
    reply(true, obj->Serialize());
    return;
  }
  if (method == "privacy.addAllow") {
    privacy->AddSiteAllowlist(params->Get("host")->AsString(""));
    reply(true, "{}");
    return;
  }
  if (method == "privacy.removeAllow") {
    privacy->RemoveSiteAllowlist(params->Get("host")->AsString(""));
    reply(true, "{}");
    return;
  }
  if (method == "privacy.clearData") {
    bool do_history = params->Get("history")->AsBool(true);
    bool do_cookies = params->Get("cookies")->AsBool(false);
    bool do_cache = params->Get("cache")->AsBool(false);
    if (do_history) history->ClearRange(0);
    if (do_cookies) {
      CefRefPtr<CefCookieManager> manager =
          CefCookieManager::GetGlobalManager(nullptr);
      if (manager) {
        manager->DeleteCookies("", "", nullptr);
      }
      if (win) {
        // Private contexts keep their own cookie jar.
        CefRefPtr<CefCookieManager> pm =
            win->tabs()->request_context_for_cookies();
        if (pm) pm->DeleteCookies("", "", nullptr);
      }
    }
    // Cache clearing requires a request-context flush; report honestly.
    reply(true, "{\"history\":" + std::string(do_history ? "true" : "false") +
                    ",\"cookies\":" + std::string(do_cookies ? "true" : "false") +
                    ",\"cacheDefered\":" +
                    std::string(do_cache ? "true" : "false") + "}");
    return;
  }

  // ---------------- permissions ----------------
  if (method == "permissions.resolve") {
    uint32_t id = static_cast<uint32_t>(params->Get("id")->AsInt(0));
    bool allow = params->Get("allow")->AsBool(false);
    bool remember = params->Get("remember")->AsBool(false);
    if (remember) {
      std::string origin = params->Get("origin")->AsString("");
      if (!origin.empty()) {
        ctx.permissions()->Set(
            origin, PermissionsService::kNotifications,
            allow ? PermissionValue::kAllow : PermissionValue::kDeny);
      }
    }
    ClientHandler::ResolvePermissionGlobally(id, allow);
    reply(true, "{}");
    return;
  }
  if (method == "permissions.all") {
    auto obj = json::Value::Object();
    for (const auto& [origin, perms] : ctx.permissions()->All()) {
      auto p = json::Value::Object();
      for (const auto& [perm, value] : perms) {
        p->Set(perm, json::MakeInt(value));
      }
      obj->Set(origin, p);
    }
    reply(true, obj->Serialize());
    return;
  }
  if (method == "permissions.set") {
    std::string origin = params->Get("origin")->AsString("");
    std::string permission = params->Get("permission")->AsString("");
    int value = static_cast<int>(params->Get("value")->AsInt(0));
    if (origin.empty() || permission.empty()) {
      reply(false, Err("missing origin/permission"));
      return;
    }
    ctx.permissions()->Set(origin, permission,
                           value == 1   ? PermissionValue::kAllow
                           : value == 2 ? PermissionValue::kDeny
                                        : PermissionValue::kAsk);
    reply(true, "{}");
    return;
  }

  // ---------------- extensions ----------------
  auto* ext = ctx.extensions();
  if (method == "extensions.list") {
    auto arr = json::Value::Array();
    for (const auto& e : ext->List()) {
      auto obj = json::Value::Object();
      obj->Set("id", json::MakeString(e.id));
      obj->Set("name", json::MakeString(e.name));
      obj->Set("version", json::MakeString(e.version));
      obj->Set("manifestVersion", json::MakeInt(e.manifest_version));
      obj->Set("enabled", json::MakeBool(e.enabled));
      obj->Set("error", json::MakeString(e.error));
      auto perms = json::Value::Array();
      for (const auto& p : e.permissions) perms->Push(json::MakeString(p));
      obj->Set("permissions", perms);
      arr->Push(obj);
    }
    reply(true, arr->Serialize());
    return;
  }
  if (method == "extensions.setEnabled") {
    reply(ext->SetEnabled(params->Get("id")->AsString(""),
                          params->Get("enabled")->AsBool(true))
              ? true
              : true,
          "{}");
    return;
  }
  if (method == "extensions.import") {
    std::string err = ext->ImportFromDirectory(params->Get("path")->AsString(""));
    if (err.empty()) {
      reply(true, "{}");
    } else {
      reply(false, Err(err));
    }
    return;
  }
  if (method == "extensions.remove") {
    reply(ext->Remove(params->Get("id")->AsString("")) ? true : true, "{}");
    return;
  }

  // ---------------- diagnostics ----------------
  if (method == "page.inspect") {
    if (win && tabs) {
      Tab* active = tabs->ActiveTab();
      if (active) {
        CefRefPtr<CefBrowser> content = win->TabBrowser(active->id);
        if (content) {
          content->GetHost()->ShowDevTools(CefWindowInfo(), nullptr,
                                           CefBrowserSettings(), CefPoint());
          reply(true, "{}");
          return;
        }
      }
    }
    reply(false, Err("no inspectable page"));
    return;
  }
  if (method == "diagnostics.info") {
    auto obj = json::Value::Object();
    obj->Set("appVersion", json::MakeString(ctx.version()));
    obj->Set("cefVersion", json::MakeString(CEF_VERSION));
    char chrome_version[64];
    std::snprintf(chrome_version, sizeof(chrome_version), "%d.%d.%d.%d",
                  CHROME_VERSION_MAJOR, CHROME_VERSION_MINOR,
                  CHROME_VERSION_BUILD, CHROME_VERSION_PATCH);
    obj->Set("chromeVersion", json::MakeString(chrome_version));
    auto& timings = ctx.timings();
    obj->Set("startupProcessMs", json::MakeInt(timings.process_start_ms));
    obj->Set("startupCefMs", json::MakeInt(timings.cef_init_end_ms));
    obj->Set("startupWindowMs", json::MakeInt(timings.first_window_ms));
    obj->Set("startupChromeUiMs", json::MakeInt(timings.chrome_ui_loaded_ms));
    obj->Set("openWindows", json::MakeInt(static_cast<int64_t>(wm->Count())));
    // Process memory snapshot.
    auto procs = json::Value::Array();
    int64_t total_kb = 0;
    for (const auto& p : ProcessStats::Snapshot()) {
      auto po = json::Value::Object();
      po->Set("pid", json::MakeInt(p.pid));
      po->Set("type", json::MakeString(p.type));
      po->Set("memoryKb", json::MakeInt(p.memory_kb));
      total_kb += p.memory_kb;
      procs->Push(po);
    }
    obj->Set("processes", procs);
    obj->Set("totalMemoryKb", json::MakeInt(total_kb));
    // Crash state: the last recorded crash (from the previous run) and
    // whether this run came back from an unclean shutdown.
    crash::CrashRecord last = crash::ReadLastCrash(GetLogsDir());
    auto cobj = json::Value::Object();
    cobj->Set("found", json::MakeBool(last.found));
    cobj->Set("time", json::MakeString(last.time));
    cobj->Set("kind", json::MakeString(last.kind));
    cobj->Set("code", json::MakeString(last.code));
    cobj->Set("address", json::MakeString(last.address));
    cobj->Set("dumpPath", json::MakeString(last.dump_path));
    obj->Set("lastCrash", cobj);
    obj->Set("previousRunCrashed", json::MakeBool(crash::PreviousRunCrashed()));
    reply(true, obj->Serialize());
    return;
  }

  // ---------------- search suggestions ----------------
  if (method == "search.suggest") {
    std::string query = params->Get("query")->AsString("");
    std::string engine = ctx.settings()->GetString(
        SettingsService::kDefaultSearch, DefaultSearchEngineId());
    const SearchEngine* engine_ptr = FindSearchEngine(engine);
    if (query.empty() || !engine_ptr || engine_ptr->suggest.empty()) {
      reply(true, "[]");
      return;
    }
    if (!ctx.settings()->GetBool(SettingsService::kSearchSuggestions, true)) {
      reply(true, "[]");
      return;
    }
    std::string url = engine_ptr->suggest;
    size_t pos = url.find("%s");
    if (pos != std::string::npos) {
      url.replace(pos, 2, query);  // Endpoint handles encoding.
    }
    CefRefPtr<CefRequest> request = CefRequest::Create();
    request->SetURL(url);
    request->SetMethod("GET");
    CefURLRequest::Create(request, CefRefPtr<SuggestRequestClient>(
                                        new SuggestRequestClient(reply)),
                          nullptr);
    return;  // Async reply.
  }

  reply(false, Err("unknown method: " + method));
}

}  // namespace odr
