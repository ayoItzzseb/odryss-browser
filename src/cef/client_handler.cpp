// ODRYSS - Client handler implementation.
#include "cef/client_handler.h"

#include <ctime>
#include <mutex>
#include <vector>

#include "app/app_context.h"
#include "bridge/bridge_router.h"
#include "cef/favicon_download_client.h"
#include "cef/main_window.h"
#include "cef/telegram_policy.h"
#include "cef/window_manager.h"
#include "downloads/download_manager.h"
#include "history/history_service.h"
#include "include/cef_urlrequest.h"
#include "navigation/url_utils.h"
#include "platform/clipboard.h"
#include "platform/paths.h"
#include "privacy/permissions_service.h"
#include "settings/settings_service.h"
#include "storage/database.h"
#include "tabs/tab_manager.h"
#include "update/update_service.h"
#include "util/json.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

}  // namespace

// Chromium windows_key_code values for shortcuts (VK codes).
namespace {
constexpr int kKeyL = 0x4C;   // 'L'
constexpr int kKeyT = 0x54;   // 'T'
constexpr int kKeyW = 0x57;   // 'W'
constexpr int kKeyR = 0x52;   // 'R'
constexpr int kKeyD = 0x44;   // 'D'
constexpr int kKeyH = 0x48;   // 'H'
constexpr int kKeyJ = 0x4A;   // 'J'
constexpr int kKeyI = 0x49;   // 'I'
constexpr int kKeyF = 0x46;   // 'F'
constexpr int kKey0 = 0x30;   // '0'
constexpr int kKeyNum0 = 0x60;      // Numpad 0
constexpr int kKeyPlus = 0xBB;      // '=' / '+' key
constexpr int kKeyMinus = 0xBD;     // '-' key
constexpr int kKeyAdd = 0x6B;       // Numpad '+'
constexpr int kKeySubtract = 0x6D;  // Numpad '-'
constexpr int kKeyTab = 0x09;
constexpr int kKeyDelete = 0x2E;
constexpr int kKeyEsc = 0x1B;
constexpr int kKeyF5 = 0x74;

constexpr uint32_t kCtrl = EVENTFLAG_CONTROL_DOWN;
constexpr uint32_t kShift = EVENTFLAG_SHIFT_DOWN;
}  // namespace

std::vector<ClientHandler*>& ClientHandler::LiveHandlers() {
  static std::vector<ClientHandler*> handlers;
  return handlers;
}

std::mutex ClientHandler::live_mutex_;

ClientHandler::ClientHandler(Role role, MainWindow* owner_window,
                             int64_t tab_id, int64_t window_slot)
    : role_(role),
      owner_window_(owner_window),
      tab_id_(tab_id),
      window_slot_(window_slot) {
  request_handler_ = CefRefPtr<OdryssRequestHandler>(new OdryssRequestHandler(this));
  if (role_ != Role::kTelegram) {
    CefMessageRouterConfig config;
    config.js_query_function = "odryssQuery";
    config.js_cancel_function = "odryssQueryCancel";
    router_ = CefMessageRouterBrowserSide::Create(config);
    bridge_handler_ = new BridgeHandler(this);
    router_->AddHandler(bridge_handler_, false);
  }

  std::lock_guard<std::mutex> lock(live_mutex_);
  LiveHandlers().push_back(this);
}

ClientHandler::~ClientHandler() {
  {
    std::lock_guard<std::mutex> lock(live_mutex_);
    auto& handlers = LiveHandlers();
    for (auto it = handlers.begin(); it != handlers.end(); ++it) {
      if (*it == this) {
        handlers.erase(it);
        break;
      }
    }
  }
  if (router_) router_->RemoveHandler(bridge_handler_);
  delete bridge_handler_;
}

bool ClientHandler::ResolvePermissionGlobally(uint32_t prompt_id, bool allow) {
  std::lock_guard<std::mutex> lock(live_mutex_);
  for (ClientHandler* handler : LiveHandlers()) {
    if (handler->ResolvePermissionPrompt(prompt_id, allow, 0)) {
      return true;
    }
  }
  return false;
}

// ----- CefClient -----

bool ClientHandler::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                             CefRefPtr<CefFrame> frame,
                                             CefProcessId target_process,
                                             CefRefPtr<CefProcessMessage> message) {
  return router_ && router_->OnProcessMessageReceived(
                         browser, frame, target_process, message);
}

// ----- CefLifeSpanHandler -----

void ClientHandler::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  browser_valid_ = true;
  if (role_ == Role::kChromeUI) {
    ODRLOG_INFO("startup: chrome UI browser created (id=%d)",
                browser->GetIdentifier());
  }
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabBrowserReady(
        tab_id_, CefBrowserView::GetForBrowser(browser), browser);
  }
}

bool ClientHandler::DoClose(CefRefPtr<CefBrowser> browser) {
  // Always allow the close; cleanup happens in OnBeforeClose.
  return false;
}

void ClientHandler::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  if (role_ == Role::kChromeUI) {
    ODRLOG_INFO("startup: chrome UI browser closing (id=%d)",
                browser->GetIdentifier());
  }
  if (router_) router_->OnBeforeClose(browser);
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabBrowserClosed(tab_id_);
  }
}

bool ClientHandler::OnBeforePopup(CefRefPtr<CefBrowser> browser,
                                  CefRefPtr<CefFrame> frame, int popup_id,
                                  const CefString& target_url,
                                  const CefString& target_frame_name,
                                  WindowOpenDisposition target_disposition,
                                  bool user_gesture,
                                  const CefPopupFeatures& popupFeatures,
                                  CefWindowInfo& windowInfo,
                                  CefRefPtr<CefClient>& client,
                                  CefBrowserSettings& settings,
                                  CefRefPtr<CefDictionaryValue>& extra_info,
                                  bool* no_javascript_access) {
  std::string url = target_url.ToString();
  if (role_ == Role::kTelegram) {
    // Never let a popup inherit the Telegram-only request context.
    if (user_gesture && owner_window_) {
      if (IsTelegramServiceUrl(url)) {
        if (browser && browser->GetMainFrame())
          browser->GetMainFrame()->LoadURL(url);
      } else if (IsExternalWebUrl(url)) {
        owner_window_->OpenPopupAsTab(url, false);
      }
    }
    return true;
  }
  // No popups without a user gesture (pop-up controls, spec 4.K).
  if (!user_gesture) {
    ODRLOG_INFO("popup blocked (no user gesture)");
    auto ev = json::Value::Object();
    ev->Set("url", json::MakeString(url));
    AppContext::instance().events().Notify("popups.blocked", ev->Serialize());
    return true;  // Cancel popup creation.
  }
  // Route everything into tabs of the same window.
  if (owner_window_) {
    bool background = target_disposition == CEF_WOD_NEW_BACKGROUND_TAB;
    owner_window_->OpenPopupAsTab(url, background);
  }
  return true;  // Cancel the native popup; the tab hosts it.
}

// ----- CefLoadHandler -----

void ClientHandler::OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                         bool is_loading, bool can_go_back,
                                         bool can_go_forward) {
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabLoadingState(tab_id_, is_loading, can_go_back,
                                             can_go_forward);
  }
}

void ClientHandler::OnLoadStart(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                TransitionType transition_type) {
  if (role_ == Role::kChromeUI && frame->IsMain()) {
    ODRLOG_INFO("startup: chrome UI main frame load started");
  }
  if (role_ == Role::kContent && frame->IsMain()) {
    owner_window_->tabs()->OnTabLoadProgress(tab_id_, 5);
  }
}

void ClientHandler::OnLoadEnd(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame, int httpStatusCode) {
  if (!frame->IsMain()) return;
  if (role_ == Role::kChromeUI) {
    const std::string url = frame->GetURL().ToString();
    const std::string chrome_url =
        AppContext::instance().InternalPageUrl("chrome");
    ODRLOG_INFO("startup: chrome UI main frame load ended (status=%d)",
                httpStatusCode);
    if (url.rfind(chrome_url, 0) == 0 && httpStatusCode == 200) {
      auto& timings = AppContext::instance().timings();
      if (timings.chrome_ui_loaded_ms == 0) {
        timings.chrome_ui_loaded_ms = NowMs();
        ODRLOG_INFO("startup: chrome UI main frame loaded");
        update::UpdateService::NoteHealthyStartup();
      }
    } else {
      ODRLOG_ERROR(
          "startup: chrome UI main frame did not load the expected page "
          "(status=%d, url=%s)",
          httpStatusCode, url.c_str());
    }
  }
  if (role_ == Role::kContent && owner_window_) {
    // Record a history visit for successful main-frame loads.
    std::string url = frame->GetURL().ToString();
    std::string title;
    Tab* tab = owner_window_->tabs()->Find(tab_id_);
    if (tab) title = tab->title;
    if (!owner_window_->is_private() && AppContext::TryInstance()) {
      AppContext::instance().history()->AddVisit(url, title);
    }
    // Per-site zoom is applied on every completed main-frame load so a saved
    // level always wins over whatever the site (or a redirect) did.
    owner_window_->ApplySiteZoom(browser, url);
  }
}

void ClientHandler::OnFindResult(CefRefPtr<CefBrowser> browser, int identifier,
                                 int count, const CefRect& selectionRect,
                                 int activeMatchOrdinal, bool finalUpdate) {
  if (role_ != Role::kContent || !owner_window_) return;
  // Only the active tab owns the visible find bar; other tabs' sessions are
  // stopped when they are left, so stale results are dropped here too.
  if (owner_window_->tabs()->ActiveTabId() != tab_id_) return;
  auto ev = json::Value::Object();
  ev->Set("identifier", json::MakeInt(identifier));
  ev->Set("count", json::MakeInt(count));
  ev->Set("ordinal", json::MakeInt(activeMatchOrdinal));
  ev->Set("finalUpdate", json::MakeBool(finalUpdate));
  ev->Set("tabId", json::MakeInt(tab_id_));
  AppContext::instance().events().Notify("find.result", ev->Serialize());
}

void ClientHandler::OnLoadError(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame, ErrorCode errorCode,
                                const CefString& errorText,
                                const CefString& failedUrl) {
  if (!frame->IsMain()) return;
  // ERR_ABORTED is normal (downloads, canceled navigations, popups).
  if (errorCode == ERR_ABORTED) return;
  if (role_ == Role::kChromeUI) {
    ODRLOG_ERROR("startup: chrome UI main frame load failed "
                 "(code=%d, error=%s, url=%s)",
                 static_cast<int>(errorCode), errorText.ToString().c_str(),
                 failedUrl.ToString().c_str());
  }
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabLoadError(tab_id_, failedUrl.ToString(),
                                          static_cast<int>(errorCode),
                                          errorText.ToString());
  }
}

// ----- CefDisplayHandler -----

void ClientHandler::OnAddressChange(CefRefPtr<CefBrowser> browser,
                                    CefRefPtr<CefFrame> frame,
                                    const CefString& url) {
  if (!frame->IsMain()) return;
  std::string u = url.ToString();
  if (role_ == Role::kContent && owner_window_) {
    last_page_url_ = u;
    owner_window_->tabs()->OnTabUrlChanged(tab_id_, u);
    owner_window_->UpdateWindowTitle();
    // Per-site zoom follows the host, including same-document navigations
    // that never trigger OnLoadEnd.
    owner_window_->ApplySiteZoom(browser, u);
  }
}

void ClientHandler::OnTitleChange(CefRefPtr<CefBrowser> browser,
                                  const CefString& title) {
  std::string t = title.ToString();
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabTitleChanged(tab_id_, t);
    owner_window_->UpdateWindowTitle();
  } else if (role_ == Role::kChromeUI) {
    // Keep native window title independent of chrome UI titles.
  }
}

void ClientHandler::OnFaviconURLChange(CefRefPtr<CefBrowser> browser,
                                       const std::vector<CefString>& icon_urls) {
  if (role_ != Role::kContent || !owner_window_) return;
  if (!owner_window_->is_private()) {
    RecordFavicon(browser, last_page_url_, icon_urls);
  }
  if (!icon_urls.empty()) {
    owner_window_->tabs()->OnTabFavicon(tab_id_, icon_urls.back().ToString());
  }
}

void ClientHandler::OnLoadingProgressChange(CefRefPtr<CefBrowser> browser,
                                            double progress) {
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabLoadProgress(
        tab_id_, progress >= 0 ? static_cast<int>(progress * 100.0) : -1);
  }
}

bool ClientHandler::OnCursorChange(CefRefPtr<CefBrowser> browser,
                                   CefCursorHandle cursor, cef_cursor_type_t type,
                                   const CefCursorInfo& custom_cursor_info) {
  return false;  // Default handling.
}

// ----- CefKeyboardHandler -----

bool ClientHandler::OnPreKeyEvent(CefRefPtr<CefBrowser> browser,
                                  const CefKeyEvent& event,
                                  CefEventHandle os_event,
                                  bool* is_keyboard_shortcut) {
  if (event.type != KEYEVENT_RAWKEYDOWN) return false;
  // Chrome UI browser has its own JS-level shortcuts; only handle keys when
  // page content is focused (content role).
  if (role_ != Role::kContent) return false;
  // Only keys that are actual browser shortcuts are consumed. Everything
  // else (typing, Ctrl+C/V/A, arrows, ...) MUST reach the page: returning
  // true here for every key made all website text fields unusable.
  return HandleShortcut(browser, event.windows_key_code, event.modifiers);
}

bool ClientHandler::HandleShortcut(CefRefPtr<CefBrowser> browser, int key_code,
                                   uint32_t modifiers) {
  if (!owner_window_) return false;
  TabManager* tabs = owner_window_->tabs();
  bool ctrl = (modifiers & kCtrl) != 0;
  bool shift = (modifiers & kShift) != 0;
  // Ctrl+Alt is AltGr on many layouts (e.g. Danish @ { [ ] }): never a shortcut.
  if ((modifiers & EVENTFLAG_ALT_DOWN) != 0) return false;

  if (ctrl && !shift) {
    switch (key_code) {
      case kKeyT: tabs->CreateTab(owner_window_->InternalUrl("start"), true, false); return true;
      case kKeyW: tabs->CloseTab(tabs->ActiveTabId()); return true;
      case kKeyR: case kKeyF5: {
        Tab* tab = tabs->ActiveTab();
        if (tab && tab->url.rfind("odrss://", 0) != 0 && browser) {
          browser->Reload();
        } else if (tab) {
          tabs->SleepTab(tab->id);
          tabs->WakeTab(tab->id);
        }
        return true;
      }
      case kKeyD: owner_window_->BookmarkCurrentPage(); return true;
      case kKeyH: tabs->CreateTab(owner_window_->InternalUrl("history"), true, false); return true;
      case kKeyJ: tabs->CreateTab(owner_window_->InternalUrl("downloads"), true, false); return true;
      case kKeyI:
        browser->GetHost()->ShowDevTools(CefWindowInfo(), nullptr,
                                         CefBrowserSettings(), CefPoint());
        return true;
      case kKeyL: owner_window_->FocusOmnibox(); return true;
      case kKeyF: owner_window_->OpenFindBar(); return true;
      case kKeyPlus: case kKeyAdd: owner_window_->ZoomActiveTab(1); return true;
      case kKeyMinus: case kKeySubtract: owner_window_->ZoomActiveTab(-1); return true;
      case kKey0: case kKeyNum0: owner_window_->ZoomActiveTab(0); return true;
      default: return false;
    }
  }
  if (ctrl && shift) {
    switch (key_code) {
      case kKeyT: tabs->ReopenClosedTab(); return true;
      // Ctrl+Shift+'=' is how '+' is typed on most layouts.
      case kKeyPlus: case kKeyAdd: owner_window_->ZoomActiveTab(1); return true;
      case kKeyMinus: case kKeySubtract: owner_window_->ZoomActiveTab(-1); return true;
      case kKeyDelete:
        owner_window_->OpenSettingsPage("privacy");
        return true;
      case kKeyI:
        browser->GetHost()->ShowDevTools(CefWindowInfo(), nullptr,
                                         CefBrowserSettings(), CefPoint());
        return true;
      default: return false;
    }
  }
  if (!ctrl && !shift && key_code == kKeyEsc) {
    if (browser) browser->StopLoad();
    return false;  // The page (dialogs, fullscreen, inputs) still sees Esc.
  }
  if (!ctrl && !shift && key_code == kKeyF5) {
    if (browser) browser->Reload();
    return true;
  }
  return false;
}

// ----- CefContextMenuHandler -----
//
// The chrome UI is a fixed-height BrowserView at the top of the window and
// cannot paint over the page below it, so a DOM menu there could never appear
// at the cursor. The menu is therefore a native menu (CefMenuModel): CEF/OS
// position it at the cursor, keep it on-screen near display edges, and
// dismiss it on outside click / Escape. Standard commands (back, forward,
// reload, cut/copy/paste, select all) are executed by CEF itself.

namespace {

enum ContextCommand {
  kCmdOpenLinkNewTab = MENU_ID_USER_FIRST,
  kCmdCopyLink,
  kCmdOpenImageNewTab,
  kCmdCopyImage,
  kCmdViewSource,
  kCmdInspect,
};

/// Link/image URLs from the page may only open as web URLs.
bool IsWebUrl(const std::string& url) {
  return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}

}  // namespace

void ClientHandler::OnBeforeContextMenu(CefRefPtr<CefBrowser> browser,
                                        CefRefPtr<CefFrame> frame,
                                        CefRefPtr<CefContextMenuParams> params,
                                        CefRefPtr<CefMenuModel> model) {
  // Start from an empty model: no stock Chromium entries leak through.
  while (model->GetCount() > 0) {
    model->RemoveAt(0);
  }
  // The chrome strip and overlay popups never show a context menu.
  if (role_ != Role::kContent || !owner_window_) return;

  const std::string link = params->GetLinkUrl().ToString().empty()
                               ? params->GetUnfilteredLinkUrl().ToString()
                               : params->GetLinkUrl().ToString();
  const std::string src = params->GetSourceUrl().ToString();
  const bool is_image =
      params->GetMediaType() == CM_MEDIATYPE_IMAGE && IsWebUrl(src);
  const bool has_selection = !params->GetSelectionText().ToString().empty();
  const int edit_flags = params->GetEditStateFlags();

  auto separator = [&]() {
    // Never lead with, or double up, separators.
    if (model->GetCount() > 0 &&
        model->GetTypeAt(model->GetCount() - 1) != MENUITEMTYPE_SEPARATOR) {
      model->AddSeparator();
    }
  };

  if (IsWebUrl(link)) {
    model->AddItem(kCmdOpenLinkNewTab, "Open link in new tab");
#if defined(_WIN32)
    model->AddItem(kCmdCopyLink, "Copy link address");
#endif
    separator();
  }
  if (is_image) {
    model->AddItem(kCmdOpenImageNewTab, "Open image in new tab");
#if defined(_WIN32)
    model->AddItem(kCmdCopyImage, "Copy image address");
#endif
    separator();
  }
  if (params->IsEditable()) {
    model->AddItem(MENU_ID_CUT, "Cut");
    model->SetEnabled(MENU_ID_CUT, (edit_flags & CM_EDITFLAG_CAN_CUT) != 0);
    model->AddItem(MENU_ID_COPY, "Copy");
    model->SetEnabled(MENU_ID_COPY, (edit_flags & CM_EDITFLAG_CAN_COPY) != 0);
    model->AddItem(MENU_ID_PASTE, "Paste");
    model->SetEnabled(MENU_ID_PASTE, (edit_flags & CM_EDITFLAG_CAN_PASTE) != 0);
    model->AddItem(MENU_ID_SELECT_ALL, "Select all");
    separator();
  } else if (has_selection) {
    model->AddItem(MENU_ID_COPY, "Copy");
    separator();
  }
  model->AddItem(MENU_ID_BACK, "Back");
  model->SetEnabled(MENU_ID_BACK, browser->CanGoBack());
  model->AddItem(MENU_ID_FORWARD, "Forward");
  model->SetEnabled(MENU_ID_FORWARD, browser->CanGoForward());
  model->AddItem(MENU_ID_RELOAD, "Reload");
  separator();
  const std::string page = params->GetPageUrl().ToString();
  if (IsWebUrl(page)) {
    model->AddItem(kCmdViewSource, "View page source");
  }
  model->AddItem(kCmdInspect, "Inspect");
}

bool ClientHandler::OnContextMenuCommand(CefRefPtr<CefBrowser> browser,
                                         CefRefPtr<CefFrame> frame,
                                         CefRefPtr<CefContextMenuParams> params,
                                         int command_id, EventFlags event_flags) {
  if (role_ != Role::kContent || !owner_window_) return false;
  TabManager* tabs = owner_window_->tabs();
  const std::string link = params->GetLinkUrl().ToString().empty()
                               ? params->GetUnfilteredLinkUrl().ToString()
                               : params->GetLinkUrl().ToString();
  const std::string src = params->GetSourceUrl().ToString();

  switch (command_id) {
    case kCmdOpenLinkNewTab:
      if (tabs && IsWebUrl(link)) tabs->CreateTab(link, false, false);
      return true;
    case kCmdOpenImageNewTab:
      if (tabs && IsWebUrl(src)) tabs->CreateTab(src, false, false);
      return true;
    case kCmdCopyLink:
      if (IsWebUrl(link)) SetClipboardText(link);
      return true;
    case kCmdCopyImage:
      if (IsWebUrl(src)) SetClipboardText(src);
      return true;
    case kCmdViewSource: {
      const std::string page = params->GetPageUrl().ToString();
      if (tabs && IsWebUrl(page)) tabs->CreateTab("view-source:" + page, false, false);
      return true;
    }
    case kCmdInspect:
      browser->GetHost()->ShowDevTools(CefWindowInfo(), nullptr,
                                       CefBrowserSettings(),
                                       CefPoint(params->GetXCoord(),
                                                params->GetYCoord()));
      return true;
    default:
      return false;  // Standard commands are executed by CEF.
  }
}

void ClientHandler::OnContextMenuDismissed(CefRefPtr<CefBrowser> browser,
                                           CefRefPtr<CefFrame> frame) {
  AppContext::instance().events().Notify("contextmenu.dismissed", "{}");
}

// ----- CefPermissionHandler -----

bool ClientHandler::OnRequestMediaAccessPermission(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const CefString& requesting_origin,
    uint32_t requested_permissions,
    CefRefPtr<CefMediaAccessCallback> callback) {
  auto ctx = AppContext::TryInstance();
  if (!ctx) return false;
  if (role_ == Role::kTelegram) {
    const std::string origin = requesting_origin.ToString();
    const bool trusted = IsTelegramServiceUrl(origin);
    const uint32_t media_mask = CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE |
                                CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE;
    const bool other = (requested_permissions & ~media_mask) != 0;
    const bool camera =
        (requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE) != 0;
    const bool microphone =
        (requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE) != 0;
    SettingsService* settings = ctx->settings();
    const bool camera_allowed = settings && settings->GetBool(
        SettingsService::kTelegramCamera, false);
    const bool microphone_allowed = settings && settings->GetBool(
        SettingsService::kTelegramMicrophone, false);
    if (!trusted || other || (camera && !camera_allowed) ||
        (microphone && !microphone_allowed)) {
      callback->Cancel();
    } else {
      callback->Continue(requested_permissions);
    }
    return true;
  }
  PermissionsService* perms = ctx->permissions();
  std::string origin = requesting_origin.ToString();
  PermissionValue stored = perms->Get(origin, PermissionsService::kCamera);
  PermissionValue stored_mic =
      perms->Get(origin, PermissionsService::kMicrophone);
  bool want_camera =
      (requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE) != 0;
  bool want_mic =
      (requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE) != 0;
  PermissionValue relevant = want_camera ? stored : stored_mic;
  if (want_camera && want_mic) {
    // Both: deny if either denied, allow if both allowed, else prompt.
    if (stored == PermissionValue::kDeny || stored_mic == PermissionValue::kDeny) {
      callback->Cancel();
      return true;
    }
    if (stored == PermissionValue::kAllow && stored_mic == PermissionValue::kAllow) {
      callback->Continue(requested_permissions);
      return true;
    }
  } else if (relevant == PermissionValue::kDeny) {
    callback->Cancel();
    return true;
  } else if (relevant == PermissionValue::kAllow) {
    callback->Continue(requested_permissions);
    return true;
  }

  // Queue a prompt for the chrome UI.
  uint32_t id = NextPromptId();
  PendingMedia pending;
  pending.callback = callback;
  pending.origin = origin;
  pending.permissions = requested_permissions;
  pending_media_[id] = pending;
  auto ev = json::Value::Object();
  ev->Set("id", json::MakeInt(id));
  ev->Set("origin", json::MakeString(origin));
  ev->Set("kind", json::MakeString("media"));
  ev->Set("permissions", json::MakeInt(static_cast<int64_t>(requested_permissions)));
  AppContext::instance().events().Notify("permissions.prompt", ev->Serialize());
  return true;
}

bool ClientHandler::OnShowPermissionPrompt(
    CefRefPtr<CefBrowser> browser, uint64_t prompt_id,
    const CefString& requesting_origin, uint32_t requested_permissions,
    CefRefPtr<CefPermissionPromptCallback> callback) {
  auto ctx = AppContext::TryInstance();
  if (!ctx) return false;
  if (role_ == Role::kTelegram) {
    const bool allowed = IsTelegramServiceUrl(requesting_origin.ToString()) &&
        ctx->settings() && ctx->settings()->GetBool(
            SettingsService::kTelegramNotifications, false);
    callback->Continue(allowed ? CEF_PERMISSION_RESULT_ACCEPT
                               : CEF_PERMISSION_RESULT_DENY);
    return true;
  }
  PermissionsService* perms = ctx->permissions();
  std::string origin = requesting_origin.ToString();
  PermissionValue stored = perms->Get(origin, PermissionsService::kNotifications);
  if (stored == PermissionValue::kAllow) {
    callback->Continue(CEF_PERMISSION_RESULT_ACCEPT);
    return true;
  }
  if (stored == PermissionValue::kDeny) {
    callback->Continue(CEF_PERMISSION_RESULT_DENY);
    return true;
  }
  uint32_t id = NextPromptId();
  PendingPrompt pending;
  pending.callback = callback;
  pending.origin = origin;
  pending.permissions = requested_permissions;
  pending.cef_prompt_id = prompt_id;
  pending_prompts_[id] = pending;
  auto ev = json::Value::Object();
  ev->Set("id", json::MakeInt(id));
  ev->Set("origin", json::MakeString(origin));
  ev->Set("kind", json::MakeString("prompt"));
  ev->Set("permissions", json::MakeInt(requested_permissions));
  AppContext::instance().events().Notify("permissions.prompt", ev->Serialize());
  return true;
}

void ClientHandler::OnDismissPermissionPrompt(
    CefRefPtr<CefBrowser> browser, uint64_t prompt_id,
    cef_permission_request_result_t result) {
  // The page navigated away; clear any pending UI prompt with this CEF id.
  for (auto it = pending_prompts_.begin(); it != pending_prompts_.end();) {
    if (it->second.cef_prompt_id == prompt_id) {
      it = pending_prompts_.erase(it);
    } else {
      ++it;
    }
  }
  AppContext::instance().events().Notify("permissions.dismissed", "{}");
}

bool ClientHandler::ResolvePermissionPrompt(uint32_t prompt_id, bool allow,
                                            uint32_t allowed_permissions) {
  auto m = pending_media_.find(prompt_id);
  if (m != pending_media_.end()) {
    if (allow) {
      m->second.callback->Continue(m->second.permissions);
    } else {
      m->second.callback->Cancel();
    }
    pending_media_.erase(m);
    return true;
  }
  auto p = pending_prompts_.find(prompt_id);
  if (p != pending_prompts_.end()) {
    p->second.callback->Continue(allow ? CEF_PERMISSION_RESULT_ACCEPT
                                       : CEF_PERMISSION_RESULT_DENY);
    pending_prompts_.erase(p);
    return true;
  }
  return false;
}

// ----- CefDownloadHandler -----

bool ClientHandler::OnBeforeDownload(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefDownloadItem> download_item,
    const CefString& suggested_name,
    CefRefPtr<CefBeforeDownloadCallback> callback) {
  if (role_ == Role::kTelegram) {
    // Keep Telegram transfers out of the global download database and events.
    callback->Continue(suggested_name, true);
  } else if (owner_window_ && owner_window_->is_private()) {
    // Keep the file download available without recording private activity.
    callback->Continue(suggested_name, true);
  } else if (AppContext::TryInstance()) {
    AppContext::instance().downloads()->OnBeforeDownload(download_item,
                                                         suggested_name,
                                                         callback);
  } else {
    // No app context (should not happen): accept the default path.
    callback->Continue("", false);
  }
  return true;
}

void ClientHandler::OnDownloadUpdated(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefDownloadItem> download_item,
    CefRefPtr<CefDownloadItemCallback> callback) {
  if (role_ == Role::kTelegram) {
    if (download_item && download_item->IsComplete() &&
        AppContext::TryInstance()) {
      AppContext::instance().events().Notify("telegram.downloadComplete", "{}");
    }
  } else if (owner_window_ && owner_window_->is_private()) {
    return;  // Private downloads are deliberately absent from global records.
  } else if (AppContext::TryInstance()) {
    AppContext::instance().downloads()->OnDownloadUpdated(download_item,
                                                          callback);
  }
}

// ----- CefAudioHandler -----

bool ClientHandler::GetAudioParameters(CefRefPtr<CefBrowser> browser,
                                      CefAudioParameters& params) {
  // Returning true starts audio CAPTURE: CEF then diverts the page's audio to
  // OnAudioStreamPacket instead of the speakers, and that handler drops every
  // packet - which silenced YouTube and every other site. Return false so
  // audio plays through the normal system output. (Consequence: no
  // started/stopped callbacks, so the tab audio indicator and audio-based
  // sleep protection no longer update; see docs/LIMITATIONS.md.)
  return false;
}

void ClientHandler::OnAudioStreamStarted(CefRefPtr<CefBrowser> browser,
                                         const CefAudioParameters& params,
                                         int channels) {
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabAudioState(tab_id_, true);
  }
}

void ClientHandler::OnAudioStreamPacket(CefRefPtr<CefBrowser> browser,
                                        const float** data, int frames,
                                        int64_t pts) {
  // Audio is not consumed; packets are dropped immediately (small CPU cost
  // only for tabs actually playing audio).
}

void ClientHandler::OnAudioStreamStopped(CefRefPtr<CefBrowser> browser) {
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabAudioState(tab_id_, false);
  }
}

void ClientHandler::OnAudioStreamError(CefRefPtr<CefBrowser> browser,
                                       const CefString& message) {
  if (role_ == Role::kContent && owner_window_) {
    owner_window_->tabs()->OnTabAudioState(tab_id_, false);
  }
}

// ----- Favicon recording -----

void ClientHandler::RecordFavicon(
    CefRefPtr<CefBrowser> browser,
    const std::string& page_url,
    const std::vector<CefString>& icon_urls) {
  if (icon_urls.empty() || page_url.empty()) return;
  if (!AppContext::TryInstance()) return;
  AppContext& ctx = AppContext::instance();

  // Prefer larger icons: last entries are usually the largest.
  std::string best = icon_urls.back().ToString();
  std::string host = UrlHost(page_url);
  if (host.empty() || best.empty()) return;

  std::string favicons_dir = ctx.favicons_dir();
  CreateDirRecursive(favicons_dir);
  std::string ext = PathExtension(best);
  if (ext.empty() || (ext != ".png" && ext != ".ico" && ext != ".jpg" &&
                      ext != ".jpeg" && ext != ".webp" && ext != ".svg")) {
    ext = ".png";
  }
  std::string safe_host;
  for (char c : host) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-') {
      safe_host.push_back(c);
    } else {
      safe_host.push_back('_');
    }
  }
  std::string target = PathJoin(favicons_dir, safe_host + ext);
  auto db = ctx.db();
  if (db && FileExists(target)) {
    auto stmt = db->Prepare("SELECT path FROM favicons WHERE host=?");
    stmt.Bind(1, host);
    if (stmt.Step() == 100) return;  // Already cached.
    auto up = db->Prepare(
        "INSERT INTO favicons(host, path, updated_ms) VALUES(?,?,0) "
        "ON CONFLICT(host) DO UPDATE SET path=excluded.path");
    up.Bind(1, host);
    up.Bind(2, target);
    up.Step();
    return;
  }

  // Download via CEF so the request bypasses page CORS entirely.
  CefRefPtr<CefRequest> request = CefRequest::Create();
  request->SetURL(best);
  request->SetMethod("GET");
  request->SetFlags(UR_FLAG_NONE);
  CefRefPtr<CefURLRequestClient> client(
      new FaviconDownloadClient(target, host));
  CefURLRequest::Create(request, client,
                        browser->GetHost()->GetRequestContext());
}

}  // namespace odr
