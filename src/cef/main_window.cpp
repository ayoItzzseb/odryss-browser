// ODRYSS - Main window implementation.
#include "cef/main_window.h"

#include <ctime>
#include <functional>
#include <memory>

#include "app/app_context.h"
#include "bookmarks/bookmark_service.h"
#include "cef/client_handler.h"
#include "cef/window_manager.h"
#include "navigation/url_utils.h"
#include "navigation/zoom_utils.h"
#include "platform/paths.h"
#include "platform/window_drag.h"
#include "settings/settings_service.h"
#include "util/cef_task_util.h"
#include "util/json.h"
#include "util/log.h"

namespace odr {

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

}  // namespace

// ----- Chrome UI view delegate (startup timing hook) -----

class MainWindow::ChromeViewDelegate : public CefBrowserViewDelegate {
 public:
  explicit ChromeViewDelegate(MainWindow* owner) : owner_(owner) {}

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  // The chrome strip keeps a controlled height in the window's box layout
  // (kChromeHeight, plus kFindBarHeight while the find bar is open).
  //
  // The width MUST be non-zero: CEF treats an empty CefSize (either
  // dimension == 0, see gfx::Size::IsEmpty and CefBrowserViewView's
  // ViewHierarchyChanged fallback) as "no preference" and falls back to the
  // web contents' preferred size. CefSize(0, kChromeHeight) made the strip
  // latch onto whatever height the chrome page had grown to (the omnibox
  // suggestion list inflated it to most of the window).
  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    return CefSize(1, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

  CefSize GetMinimumSize(CefRefPtr<CefView> view) override {
    return CefSize(1, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

  CefSize GetMaximumSize(CefRefPtr<CefView> view) override {
    return CefSize(0xFFFF, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

  void OnBrowserCreated(CefRefPtr<CefBrowserView> browser_view,
                        CefRefPtr<CefBrowser> browser) override {}
  void OnBrowserDestroyed(CefRefPtr<CefBrowserView> browser_view,
                          CefRefPtr<CefBrowser> browser) override {}

 private:
  MainWindow* owner_;
  IMPLEMENT_REFCOUNTING(ChromeViewDelegate);
};

class MainWindow::ChromePanelDelegate : public CefPanelDelegate {
 public:
  explicit ChromePanelDelegate(MainWindow* owner) : owner_(owner) {}

  // Same rule as ChromeViewDelegate: non-empty size or CEF ignores it
  // (either dimension == 0 means "no preference").
  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    return CefSize(1, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

  CefSize GetMinimumSize(CefRefPtr<CefView> view) override {
    return CefSize(1, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

  CefSize GetMaximumSize(CefRefPtr<CefView> view) override {
    return CefSize(0xFFFF, owner_ ? owner_->chrome_height() : MainWindow::kChromeHeight);
  }

 private:
  MainWindow* owner_;
  IMPLEMENT_REFCOUNTING(ChromePanelDelegate);
};

// ----- Omnibox suggestion overlay view delegate -----

// A delegate is REQUIRED: without one the BrowserView defaults to Chrome
// runtime style and CEF rejects attaching it to this Alloy style window
// ("Cannot add Chrome style BrowserView to Alloy style Window").
class MainWindow::SuggestViewDelegate : public CefBrowserViewDelegate {
 public:
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  IMPLEMENT_REFCOUNTING(SuggestViewDelegate);
};

// ----- Content view delegate (per-tab hooks) -----

class MainWindow::TabViewDelegate : public CefBrowserViewDelegate {
 public:
  TabViewDelegate(MainWindow* owner, int64_t tab_id)
      : owner_(owner), tab_id_(tab_id) {}

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  void OnBrowserCreated(CefRefPtr<CefBrowserView> browser_view,
                        CefRefPtr<CefBrowser> browser) override {
    if (owner_) {
      owner_->tabs()->OnTabBrowserReady(tab_id_, browser_view, browser);
    }
  }

  void OnBrowserDestroyed(CefRefPtr<CefBrowserView> browser_view,
                          CefRefPtr<CefBrowser> browser) override {
    if (owner_) {
      owner_->ForgetTabView(tab_id_);
    }
  }

 private:
  MainWindow* owner_;
  int64_t tab_id_;
  IMPLEMENT_REFCOUNTING(TabViewDelegate);
};

class MainWindow::TelegramViewDelegate : public CefBrowserViewDelegate {
 public:
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    return CefSize(380, 1);
  }

  CefSize GetMinimumSize(CefRefPtr<CefView> view) override {
    return CefSize(300, 1);
  }

 private:
  IMPLEMENT_REFCOUNTING(TelegramViewDelegate);
};

MainWindow::MainWindow(int64_t slot, bool is_private)
    : slot_(slot), is_private_(is_private), tab_manager_(slot, is_private) {}

MainWindow::~MainWindow() = default;

bool MainWindow::IsChromeView(CefRefPtr<CefView> view) const {
  return chrome_view_ && view && chrome_view_->IsSame(view);
}

CefRefPtr<CefBrowser> MainWindow::ChromeBrowser() const {
  return chrome_view_ ? chrome_view_->GetBrowser() : nullptr;
}

CefRefPtr<CefBrowser> MainWindow::TabBrowser(int64_t tab_id) const {
  auto it = tab_views_.find(tab_id);
  if (it == tab_views_.end()) return nullptr;
  return it->second ? it->second->GetBrowser() : nullptr;
}

std::string MainWindow::InternalUrl(const std::string& page) const {
  return AppContext::instance().InternalPageUrl(page);
}

void MainWindow::Create(const std::string& start_url, bool restore_session) {
  window_ = CefWindow::CreateTopLevelWindow(this);
  window_->SetTitle("ODRYSS");

  // Vertical box layout: chrome strip + a horizontal content surface.
  CefBoxLayoutSettings box_settings;
  box_settings.horizontal = 0;
  box_settings.default_flex = 0;
  layout_ = window_->SetToBoxLayout(box_settings);

  auto chrome_handler = CefRefPtr<ClientHandler>(
      new ClientHandler(ClientHandler::Role::kChromeUI, this, 0, slot_));
  chrome_view_ = CefBrowserView::CreateBrowserView(
      chrome_handler, InternalUrl("chrome").c_str(), CefBrowserSettings(),
      nullptr, tab_manager_.request_context(),
      CefRefPtr<ChromeViewDelegate>(new ChromeViewDelegate(this)));
  window_->AddChildView(chrome_view_);
  if (layout_) {
    layout_->SetFlexForView(chrome_view_, 0);
  }

  content_panel_ = CefPanel::CreatePanel(nullptr);
  CefBoxLayoutSettings content_settings;
  content_settings.horizontal = 1;
  content_settings.default_flex = 1;
  content_layout_ = content_panel_->SetToBoxLayout(content_settings);
  window_->AddChildView(content_panel_);
  if (layout_) layout_->SetFlexForView(content_panel_, 1);

  tab_manager_.SetViewFactory(
      [this](Tab* tab, const std::string& url,
             CefRefPtr<CefRequestContext> ctx) {
        return CreateTabView(tab, url, ctx);
      });
  tab_manager_.SetEventFn(
      [this](const std::string& name, const std::string& payload) {
        AppContext::instance().events().Notify(name, payload);
        OnTabEvent(name, payload);
      });

  window_->CenterWindow(CefSize(1200, 820));
  window_->Show();
  window_created_ = true;
  window_->Layout();

  auto& timings = AppContext::instance().timings();
  timings.first_window_ms = NowMs();

  int restored = tab_manager_.RestoreSession(restore_session && !is_private_);
  ODRLOG_INFO("startup: session %s -> %d tab(s)",
              restore_session ? "restore" : "fresh", restored);
  if (restored == 0) {
    tab_manager_.CreateTab(
        start_url.empty() ? InternalUrl("start") : start_url, true, false);
  } else {
    BroadcastTabListToChrome();
  }
}

void MainWindow::BroadcastTabListToChrome() {
  // Force a list push after restore so the strip is populated.
  tab_manager_.ActivateTab(tab_manager_.ActiveTabId());
}

CefRefPtr<CefBrowserView> MainWindow::CreateTabView(
    Tab* tab, const std::string& url, CefRefPtr<CefRequestContext> context) {
  if (!window_created_) return nullptr;
  // Internal odrss:// pages must load through the embedded UI server: CEF's
  // Chrome bootstrap renders custom-scheme responses as source text, not
  // HTML (docs/ARCHITECTURE.md). This is the single load choke point for
  // tabs created, woken, duplicated, reopened, or session-restored.
  std::string load_url = AppContext::TryInstance()
                             ? AppContext::instance().ResolveLoadUrl(url)
                             : url;
  auto handler = CefRefPtr<ClientHandler>(
      new ClientHandler(ClientHandler::Role::kContent, this, tab->id, slot_));
  auto delegate = CefRefPtr<TabViewDelegate>(new TabViewDelegate(this, tab->id));
  auto view = CefBrowserView::CreateBrowserView(handler, load_url,
                                                CefBrowserSettings(), nullptr,
                                                context, delegate);
  if (view && content_panel_) {
    content_panel_->AddChildView(view);
    view->SetVisible(false);
    if (content_layout_) content_layout_->SetFlexForView(view, 1);
    tab_views_[tab->id] = view;
  }
  return view;
}

void MainWindow::OnTabEvent(const std::string& name, const std::string& payload) {
  if (name == "tabs.activated") {
    auto ev = json::Value::Parse(payload);
    if (!ev) return;
    int64_t id = ev->Get("id")->AsInt(0);
    ActivateTabView(FindViewForTab(id));
    UpdateWindowTitle();
    // A find session belongs to the tab it was started in; leaving the tab
    // closes the find bar (Chrome does the same).
    if (find_bar_open_) CloseFindBar();
    Tab* tab = tab_manager_.Find(id);
    if (tab) ApplySiteZoom(TabBrowser(id), tab->url);
  } else if (name == "tabs.list") {
    RepositionViews();
  }
}

CefRefPtr<CefBrowserView> MainWindow::FindViewForTab(int64_t tab_id) {
  auto it = tab_views_.find(tab_id);
  if (it != tab_views_.end()) return it->second;
  return nullptr;
}

void MainWindow::ForgetTabView(int64_t tab_id) {
  tab_views_.erase(tab_id);
}

void MainWindow::ActivateTabView(CefRefPtr<CefBrowserView> view) {
  for (const auto& [id, v] : tab_views_) {
    if (v && (!view || !v->IsSame(view))) {
      v->SetVisible(false);
    }
  }
  active_tab_view_ = view;
  if (view && window_) {
    view->SetVisible(true);
    view->RequestFocus();
  }
  if (content_layout_ && view)
    content_layout_->SetFlexForView(view, 1);
  RepositionViews();
}

void MainWindow::EnsureTelegramView() {
  if (telegram_view_ || !content_panel_ || is_private_ || !AppContext::TryInstance())
    return;
  CefRefPtr<CefRequestContext> context =
      AppContext::instance().windows()->TelegramRequestContext();
  auto handler = CefRefPtr<ClientHandler>(
      new ClientHandler(ClientHandler::Role::kTelegram, this, 0, slot_));
  telegram_view_ = CefBrowserView::CreateBrowserView(
      handler, "https://web.telegram.org/k/", CefBrowserSettings(), nullptr,
      context, CefRefPtr<TelegramViewDelegate>(new TelegramViewDelegate()));
  if (!telegram_view_) return;
  content_panel_->AddChildView(telegram_view_);
  telegram_view_->SetVisible(false);
  if (content_layout_) content_layout_->SetFlexForView(telegram_view_, 0);
}

bool MainWindow::SetTelegramPanelVisible(bool visible) {
  if (is_private_) return false;
  if (visible) EnsureTelegramView();
  if (visible && !telegram_view_) return false;
  telegram_panel_visible_ = visible;
  if (telegram_view_) telegram_view_->SetVisible(visible);
  if (content_layout_) {
    if (active_tab_view_)
      content_layout_->SetFlexForView(active_tab_view_, 1);
    if (telegram_view_)
      content_layout_->SetFlexForView(telegram_view_, 0);
  }
  if (visible && telegram_view_) telegram_view_->RequestFocus();
  RepositionViews();
  return true;
}

void MainWindow::RepositionViews() {
  // The root vertical layout owns chrome/content; content is a nested row.
  if (window_) {
    window_->Layout();
  }
}

void MainWindow::LayoutKeeperTick() {
  if (!window_ || !layout_) return;
  // Re-assert flex weights; harmless and keeps the strip pinned even if a
  // stray layout pass resets them.
  if (chrome_view_) {
    layout_->SetFlexForView(chrome_view_, 0);
  }
  if (content_panel_) layout_->SetFlexForView(content_panel_, 1);
  if (active_tab_view_ && content_layout_)
    content_layout_->SetFlexForView(active_tab_view_, 1);
  if (telegram_view_ && content_layout_)
    content_layout_->SetFlexForView(telegram_view_, 0);
  window_->Layout();
  PostToUIThreadDelayed([this]() { LayoutKeeperTick(); }, 1000);
}

void MainWindow::UpdateWindowTitle() {
  if (!window_) return;
  Tab* tab = tab_manager_.ActiveTab();
  std::string title = tab && !tab->title.empty() ? tab->title : "ODRYSS";
  window_->SetTitle((title + " - ODRYSS").c_str());
}

void MainWindow::FocusOmnibox() {
  if (chrome_view_ && chrome_view_->GetBrowser()) {
    chrome_view_->GetBrowser()->GetMainFrame()->ExecuteJavaScript(
        "window.odryss && window.odryss.focusOmnibox && "
        "window.odryss.focusOmnibox();",
        "", 0);
  }
  if (window_) window_->Activate();
}

void MainWindow::ShowChromeUI() {
  if (chrome_view_ && window_) {
    chrome_view_->RequestFocus();
  }
}

// ----- Find in page + zoom -----

void MainWindow::SetFindBarVisible(bool visible) {
  if (!window_) return;
  const int target = visible ? kChromeHeight + kFindBarHeight : kChromeHeight;
  if (target != chrome_height_) {
    chrome_height_ = target;
    // The BrowserView's preferred height comes from ChromeViewDelegate, so
    // the view must invalidate its cached size before the window relayouts.
    if (chrome_view_) chrome_view_->InvalidateLayout();
    window_->Layout();
  }
  if (find_bar_open_ == visible) return;
  find_bar_open_ = visible;
  if (visible) {
    Tab* active = tab_manager_.ActiveTab();
    find_tab_id_ = active ? active->id : 0;
  } else {
    StopFindingInActiveTab(true);
    find_tab_id_ = 0;
    if (active_tab_view_) active_tab_view_->RequestFocus();
  }
}

void MainWindow::OpenFindBar() {
  SetFindBarVisible(true);
  if (chrome_view_ && chrome_view_->GetBrowser() &&
      chrome_view_->GetBrowser()->GetMainFrame()) {
    // Focus moves from the page into the chrome strip so typing reaches the
    // find input (the chrome page focuses it from focusFind()).
    chrome_view_->RequestFocus();
    chrome_view_->GetBrowser()->GetMainFrame()->ExecuteJavaScript(
        "window.odryss && window.odryss.focusFind && "
        "window.odryss.focusFind();",
        "", 0);
  }
  if (window_) window_->Activate();
}

void MainWindow::CloseFindBar() {
  const bool was_open = find_bar_open_;
  SetFindBarVisible(false);
  if (!was_open || !AppContext::TryInstance()) return;
  auto ev = json::Value::Object();
  ev->Set("slot", json::MakeInt(slot_));
  AppContext::instance().events().Notify("find.closed", ev->Serialize());
}

void MainWindow::FindInActiveTab(const std::string& text, bool forward,
                                 bool find_next, bool match_case) {
  Tab* tab = tab_manager_.ActiveTab();
  if (!tab) return;
  CefRefPtr<CefBrowser> browser = TabBrowser(tab->id);
  if (!browser) return;
  if (text.empty()) {
    browser->GetHost()->StopFinding(false);
    return;
  }
  find_tab_id_ = tab->id;
  browser->GetHost()->Find(CefString(text.c_str()), forward, match_case,
                           find_next);
}

void MainWindow::StopFindingInActiveTab(bool clear_selection) {
  CefRefPtr<CefBrowser> browser =
      find_tab_id_ ? TabBrowser(find_tab_id_) : nullptr;
  if (!browser) {
    Tab* active = tab_manager_.ActiveTab();
    if (active) browser = TabBrowser(active->id);
  }
  if (browser) browser->GetHost()->StopFinding(clear_selection);
}

void MainWindow::ZoomActiveTab(int direction) {
  Tab* tab = tab_manager_.ActiveTab();
  if (!tab) return;
  // Internal pages have no meaningful site zoom; skip the browser's own UI
  // (which is served over loopback and would otherwise look like a site).
  if (AppContext::TryInstance() &&
      AppContext::instance().IsInternalUiUrl(tab->url)) {
    return;
  }
  std::string host = UrlHost(tab->url);
  if (host.empty()) return;
  CefRefPtr<CefBrowser> browser = TabBrowser(tab->id);
  if (!browser) return;

  const int current = ZoomPercentFromLevel(browser->GetHost()->GetZoomLevel());
  const int next =
      direction == 0 ? kZoomDefaultPercent : NextZoomPercent(current, direction);
  browser->GetHost()->SetZoomLevel(ZoomLevelFromPercent(next));

  // Persist per site; 100% means "no override".
  if (AppContext::TryInstance() && AppContext::instance().settings()) {
    auto* settings = AppContext::instance().settings();
    const std::string key = ZoomSettingsKey(host);
    settings->SetString(key.c_str(),
                        next == kZoomDefaultPercent ? "" : std::to_string(next));
  }

  auto ev = json::Value::Object();
  ev->Set("percent", json::MakeInt(next));
  ev->Set("host", json::MakeString(host));
  ev->Set("slot", json::MakeInt(slot_));
  AppContext::instance().events().Notify("zoom.changed", ev->Serialize());
}

void MainWindow::ApplySiteZoom(CefRefPtr<CefBrowser> browser,
                               const std::string& url) {
  if (!browser || url.empty() || !AppContext::TryInstance()) return;
  // Never zoom the browser's own UI pages; they are served over loopback and
  // a zoom saved for a local dev server on 127.0.0.1 must not leak into them.
  if (AppContext::instance().IsInternalUiUrl(url)) return;
  std::string host = UrlHost(url);
  if (host.empty()) return;
  auto* settings = AppContext::instance().settings();
  if (!settings) return;
  const std::string key = ZoomSettingsKey(host);
  const int percent =
      ClampZoomPercent(settings->GetInt(key.c_str(), kZoomDefaultPercent));
  browser->GetHost()->SetZoomLevel(ZoomLevelFromPercent(percent));
}

// ----- Omnibox suggestion popup (overlay BrowserView) -----

CefRefPtr<CefBrowser> MainWindow::SuggestBrowser() const {
  return suggest_view_ ? suggest_view_->GetBrowser() : nullptr;
}

void MainWindow::EnsureSuggestView() {
  if (suggest_view_ || !window_) return;
  // Same handler shape as the chrome strip: bridge access, no tab tracking.
  auto handler = CefRefPtr<ClientHandler>(
      new ClientHandler(ClientHandler::Role::kChromeUI, this, -1, slot_));
  suggest_view_ = CefBrowserView::CreateBrowserView(
      handler, InternalUrl("suggest"), CefBrowserSettings(), nullptr,
      tab_manager_.request_context(),
      CefRefPtr<SuggestViewDelegate>(new SuggestViewDelegate()));
  if (!suggest_view_) {
    ODRLOG_ERROR("suggest: failed to create overlay browser view");
    return;
  }
  // CUSTOM docking lets us set exact window-relative bounds (SetBounds is a
  // no-op for every other docking mode). can_activate=false keeps OS focus
  // in the omnibox while the popup is shown, so keyboard navigation and the
  // blur lifecycle stay on the chrome page.
  suggest_controller_ = window_->AddOverlayView(
      suggest_view_, CEF_DOCKING_MODE_CUSTOM, false);
  if (!suggest_controller_) {
    ODRLOG_ERROR("suggest: AddOverlayView failed");
    suggest_view_ = nullptr;
    return;
  }
  suggest_controller_->SetVisible(false);
}

void MainWindow::ShowSuggestPopup(const std::string& items_json,
                                  const CefRect& rect, int selected) {
  if (!window_created_ || items_json.empty()) return;
  EnsureSuggestView();
  if (!suggest_controller_ || !suggest_controller_->IsValid()) return;
  suggest_items_json_ = items_json;
  suggest_sel_ = selected;
  suggest_menu_ = false;
  suggest_controller_->SetBounds(rect);
  suggest_controller_->SetVisible(true);
  suggest_visible_ = true;
  CefRefPtr<CefBrowser> browser = SuggestBrowser();
  if (browser && browser->GetMainFrame()) {
    // The overlay page may still be loading on first use; OnSuggestPageReady
    // replays this render if window.Suggest is not up yet.
    std::string js =
        "window.Suggest && window.Suggest.render && window.Suggest.render(" +
        items_json + "," + std::to_string(selected) + ");";
    browser->GetMainFrame()->ExecuteJavaScript(js, "", 0);
  }
}

void MainWindow::HideSuggestPopup() {
  // Suggestion lifecycle events (omnibox blur etc.) must not close the menu.
  if (suggest_menu_) return;
  suggest_visible_ = false;
  suggest_items_json_.clear();
  suggest_sel_ = -1;
  if (suggest_controller_ && suggest_controller_->IsValid()) {
    suggest_controller_->SetVisible(false);
  }
}

void MainWindow::ShowMenuPopup(const std::string& items_json, CefRect rect) {
  if (!window_created_ || items_json.empty()) return;
  EnsureSuggestView();
  if (!suggest_controller_ || !suggest_controller_->IsValid()) return;
  // Keep the whole menu inside the window (right/bottom edges first, then
  // the left/top margin).
  const CefSize ws = window_->GetSize();
  if (rect.x + rect.width > ws.width - 4) rect.x = ws.width - 4 - rect.width;
  if (rect.y + rect.height > ws.height - 4) rect.y = ws.height - 4 - rect.height;
  if (rect.x < 4) rect.x = 4;
  if (rect.y < 0) rect.y = 0;
  if (rect.width > ws.width - 8) rect.width = ws.width - 8;
  if (rect.height > ws.height - 4) rect.height = ws.height - 4;
  suggest_items_json_ = items_json;
  suggest_sel_ = -1;
  suggest_menu_ = true;
  suggest_controller_->SetBounds(rect);
  suggest_controller_->SetVisible(true);
  suggest_visible_ = true;
  CefRefPtr<CefBrowser> browser = SuggestBrowser();
  if (browser && browser->GetMainFrame()) {
    // If the page is still loading, OnSuggestPageReady replays this render.
    browser->GetMainFrame()->ExecuteJavaScript(
        "window.Suggest && window.Suggest.renderMenu && "
        "window.Suggest.renderMenu(" + items_json + ");", "", 0);
  }
}

void MainWindow::HideMenuPopup() {
  if (!suggest_menu_) return;
  suggest_menu_ = false;
  HideSuggestPopup();
}

void MainWindow::OnMenuPick(const std::string& id) {
  if (!suggest_visible_ || !suggest_menu_) return;
  // Only ids the chrome page generated ("m<number>") are forwarded.
  if (id.empty() || id.size() > 8 || id[0] != 'm') return;
  for (size_t i = 1; i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9') return;
  }
  HideMenuPopup();
  CefRefPtr<CefBrowser> chrome = ChromeBrowser();
  if (chrome && chrome->GetMainFrame()) {
    chrome->GetMainFrame()->ExecuteJavaScript(
        "window.odryss && window.odryss._onEvent && "
        "window.odryss._onEvent({\"event\":\"menu.pick\","
        "\"data\":{\"id\":\"" + id + "\"}});", "", 0);
  }
}

void MainWindow::SelectSuggestItem(int index) {
  if (!suggest_visible_) return;
  suggest_sel_ = index;
  CefRefPtr<CefBrowser> browser = SuggestBrowser();
  if (browser && browser->GetMainFrame()) {
    std::string js =
        "window.Suggest && window.Suggest.select && window.Suggest.select(" +
        std::to_string(index) + ");";
    browser->GetMainFrame()->ExecuteJavaScript(js, "", 0);
  }
}

void MainWindow::OnSuggestPageReady() {
  if (!suggest_visible_ || suggest_items_json_.empty()) return;
  CefRefPtr<CefBrowser> browser = SuggestBrowser();
  if (browser && browser->GetMainFrame()) {
    std::string js = suggest_menu_
        ? "window.Suggest && window.Suggest.renderMenu && "
          "window.Suggest.renderMenu(" + suggest_items_json_ + ");"
        : "window.Suggest && window.Suggest.render && window.Suggest.render(" +
          suggest_items_json_ + "," + std::to_string(suggest_sel_) + ");";
    browser->GetMainFrame()->ExecuteJavaScript(js, "", 0);
  }
}

void MainWindow::OnSuggestPick(int index) {
  if (!suggest_visible_ || index < 0) return;
  HideSuggestPopup();
  // Routed through the owning window's chrome page so all navigation state
  // (items, hide-on-nav, blur) stays in chrome.ts.
  CefRefPtr<CefBrowser> chrome = ChromeBrowser();
  if (chrome && chrome->GetMainFrame()) {
    std::string js =
        "window.odryss && window.odryss._onEvent && "
        "window.odryss._onEvent({\"event\":\"suggest.pick\"," 
        "\"data\":{\"index\":" + std::to_string(index) + "}});";
    chrome->GetMainFrame()->ExecuteJavaScript(js, "", 0);
  }
}

void MainWindow::BookmarkCurrentPage() {
  Tab* tab = tab_manager_.ActiveTab();
  if (!tab) return;
  auto* bookmarks = AppContext::instance().bookmarks();
  auto existing = bookmarks->FindByUrl(tab->url);
  if (existing) {
    bookmarks->Remove(existing->id);
  } else {
    bookmarks->Add(AppContext::instance().bookmarks()->kBarId, tab->title,
                   tab->url);
  }
  auto ev = json::Value::Object();
  ev->Set("url", json::MakeString(tab->url));
  ev->Set("bookmarked", json::MakeBool(existing == nullptr));
  AppContext::instance().events().Notify("bookmarks.changed", ev->Serialize());
}

void MainWindow::OpenSettingsPage(const std::string& section) {
  tab_manager_.CreateTab(InternalUrl("settings") + "#" + section,
                         true, false);
}

void MainWindow::OpenPopupAsTab(const std::string& url, bool background) {
  tab_manager_.CreateTab(
      url.empty() ? InternalUrl("start") : url, !background,
                         false);
}

void MainWindow::ToggleMaximize() {
  if (!window_) return;
  if (window_->IsMaximized()) {
    window_->Restore();
  } else {
    window_->Maximize();
  }
  RepositionViews();
}

void MainWindow::MinimizeWindow() {
  if (window_) window_->Minimize();
}

void MainWindow::CloseWindow() {
  if (window_) window_->Close();
}

void MainWindow::BeginDrag() {
  if (!window_) return;
  void* handle = reinterpret_cast<void*>(window_->GetWindowHandle());
  BeginNativeWindowDrag(handle);
}

// ----- CefWindowDelegate -----

cef_runtime_style_t MainWindow::GetWindowRuntimeStyle() {
  return CEF_RUNTIME_STYLE_ALLOY;
}

bool MainWindow::IsFrameless(CefRefPtr<CefWindow> window) {
  return true;  // ODRYSS draws its own title bar + tabs.
}

bool MainWindow::CanResize(CefRefPtr<CefWindow> window) {
  return true;
}

void MainWindow::OnWindowCreated(CefRefPtr<CefWindow> window) {
  ODRLOG_INFO("window: native window created (slot=%lld)",
              static_cast<long long>(slot_));
}

bool MainWindow::CanClose(CefRefPtr<CefWindow> window) {
  // Closing the window destroys its browsers; persist the session first.
  ODRLOG_INFO("window: close requested (slot=%lld)",
              static_cast<long long>(slot_));
  tab_manager_.PersistSession();
  return true;
}

void MainWindow::OnWindowClosing(CefRefPtr<CefWindow> window) {
  ODRLOG_INFO("window: closing (slot=%lld)", static_cast<long long>(slot_));
  tab_manager_.PersistSession();
  // From here on the tabs are being torn down for good; their removals must
  // not overwrite the session saved above.
  tab_manager_.BeginWindowClose();
}

void MainWindow::OnWindowDestroyed(CefRefPtr<CefWindow> window) {
  ODRLOG_INFO("window: destroyed callback (slot=%lld)",
              static_cast<long long>(slot_));
  // The overlay widget dies with the window widget; drop the references.
  suggest_controller_ = nullptr;
  suggest_view_ = nullptr;
  if (AppContext::TryInstance()) {
    AppContext::instance().windows()->OnWindowDestroyed(this);
  }
}

void MainWindow::OnWindowBoundsChanged(CefRefPtr<CefWindow> window,
                                       const CefRect& new_bounds) {
  RepositionViews();
}

void MainWindow::OnWindowActivationChanged(CefRefPtr<CefWindow> window,
                                           bool active) {
  auto ev = json::Value::Object();
  ev->Set("active", json::MakeBool(active));
  ev->Set("slot", json::MakeInt(slot_));
  AppContext::instance().events().Notify("window.activation", ev->Serialize());
}

}  // namespace odr
