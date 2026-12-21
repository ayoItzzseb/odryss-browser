// ODRYSS - Frameless main window hosting the chrome UI BrowserView (top) and
// one BrowserView per tab (below). Implements CefWindowDelegate.
#ifndef ODRYSS_CEF_MAIN_WINDOW_H_
#define ODRYSS_CEF_MAIN_WINDOW_H_

#include <map>
#include <string>

#include "include/views/cef_browser_view.h"
#include "include/views/cef_window.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window_delegate.h"
#include "tabs/tab_manager.h"

namespace odr {

class MainWindow : public CefWindowDelegate {
 public:
  static constexpr int kChromeHeight = 76;   // DIPs (base chrome strip).
  static constexpr int kFindBarHeight = 34;  // Extra DIPs while find is open.

  MainWindow(int64_t slot, bool is_private);
  ~MainWindow() override;

  /// Creates the window, the chrome UI browser, and initial tabs.
  /// Must be called on the browser UI thread after CefInitialize.
  void Create(const std::string& start_url, bool restore_session);

  int64_t slot() const { return slot_; }
  bool is_private() const { return is_private_; }
  TabManager* tabs() { return &tab_manager_; }
  CefRefPtr<CefWindow> window() const { return window_; }
  /// The chrome UI (top surface) browser, for event broadcasting.
  CefRefPtr<CefBrowser> ChromeBrowser() const;
  /// The content browser of a tab (null when asleep/new).
  CefRefPtr<CefBrowser> TabBrowser(int64_t tab_id) const;
  /// URL of an internal UI page (embedded localhost server).
  std::string InternalUrl(const std::string& page) const;
  bool IsChromeView(CefRefPtr<CefView> view) const;

  // Tab-manager view factory (creates + attaches content BrowserViews).
  CefRefPtr<CefBrowserView> CreateTabView(Tab* tab, const std::string& url,
                                          CefRefPtr<CefRequestContext> context);

  /// TabManager events -> visibility/layout updates.
  void OnTabEvent(const std::string& name, const std::string& payload);

  // Chrome UI actions (bridge entry points).
  void FocusOmnibox();
  void UpdateWindowTitle();
  void BookmarkCurrentPage();
  void OpenSettingsPage(const std::string& section);
  void OpenPopupAsTab(const std::string& url, bool background);
  /// Shows or hides the isolated Telegram side panel. Private windows reject it.
  bool SetTelegramPanelVisible(bool visible);
  bool telegram_panel_visible() const { return telegram_panel_visible_; }
  void ToggleMaximize();
  void MinimizeWindow();
  void CloseWindow();
  void BeginDrag();
  void ShowChromeUI();

  // ----- Find in page + zoom -----
  /// Current height of the chrome strip in DIPs (grows while find is open).
  int chrome_height() const { return chrome_height_; }
  bool find_bar_open() const { return find_bar_open_; }
  /// Shows or hides the in-page find bar. Opening grows the chrome strip so
  /// the find row below the toolbar is really visible; closing shrinks it
  /// back and returns focus to the active tab.
  void SetFindBarVisible(bool visible);
  /// Ctrl+F entry point (also called by the bridge): opens the find bar and
  /// focuses its text input inside the chrome page.
  void OpenFindBar();
  /// Closes the find bar, stops the active find session and refocuses the tab.
  void CloseFindBar();
  /// Runs or advances a find on the active tab's browser.
  void FindInActiveTab(const std::string& text, bool forward, bool find_next,
                       bool match_case);
  void StopFindingInActiveTab(bool clear_selection);
  /// Zoom direction: +1 zoom in, -1 zoom out, 0 reset to 100%.
  void ZoomActiveTab(int direction);
  /// Applies the persisted per-site zoom for |url| to |browser|.
  void ApplySiteZoom(CefRefPtr<CefBrowser> browser, const std::string& url);

  // Omnibox suggestion popup: a small overlay BrowserView that floats above
  // the tab content without resizing the page viewport. The chrome page owns
  // the suggestion state; native only positions/shows the surface.
  void ShowSuggestPopup(const std::string& items_json, const CefRect& rect,
                        int selected);
  void HideSuggestPopup();
  void SelectSuggestItem(int index);
  /// The overlay page finished loading (replays a pending render).
  void OnSuggestPageReady();
  /// Item clicked inside the overlay; forwarded to this window's chrome page.
  void OnSuggestPick(int index);

  // Main menu: rendered by the same overlay view (ui/suggest/ "menu" mode)
  // because the 76 DIP chrome strip would clip a DOM menu. |items_json| is a
  // JSON array of {id,label,accel,sep}; |rect| is in window DIPs and is
  // clamped to the window here.
  void ShowMenuPopup(const std::string& items_json, CefRect rect);
  /// Hides the popup only when it is currently showing the menu.
  void HideMenuPopup();
  /// Row clicked in the overlay menu; forwarded to the chrome page.
  void OnMenuPick(const std::string& id);

  /// Resizes the content area after any geometry change.
  void RepositionViews();

  // ----- CefWindowDelegate -----
  bool CanClose(CefRefPtr<CefWindow> window) override;
  void OnWindowCreated(CefRefPtr<CefWindow> window) override;
  void OnWindowClosing(CefRefPtr<CefWindow> window) override;
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override;
  void OnWindowBoundsChanged(CefRefPtr<CefWindow> window,
                             const CefRect& new_bounds) override;
  void OnWindowActivationChanged(CefRefPtr<CefWindow> window,
                                 bool active) override;
  cef_runtime_style_t GetWindowRuntimeStyle() override;
  bool IsFrameless(CefRefPtr<CefWindow> window) override;
  bool CanResize(CefRefPtr<CefWindow> window) override;

 private:
  class ChromeViewDelegate;
  class ChromePanelDelegate;
  class TabViewDelegate;
  class SuggestViewDelegate;
  class TelegramViewDelegate;

  CefRefPtr<CefBrowserView> FindViewForTab(int64_t tab_id);
  void ActivateTabView(CefRefPtr<CefBrowserView> view);
  void BroadcastTabListToChrome();
  void EnsureSuggestView();
  CefRefPtr<CefBrowser> SuggestBrowser() const;
  /// Removes a destroyed view from the tracking map (delegate callback).
  void ForgetTabView(int64_t tab_id);
  /// Periodic layout safety net (strip height assertion).
  void LayoutKeeperTick();
  void EnsureTelegramView();

  int64_t slot_;
  bool is_private_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefBoxLayout> layout_;
  CefRefPtr<CefPanel> content_panel_;
  CefRefPtr<CefBoxLayout> content_layout_;
  CefRefPtr<CefBrowserView> chrome_view_;
  CefRefPtr<CefBrowserView> active_tab_view_;
  CefRefPtr<CefBrowserView> telegram_view_;
  CefRefPtr<CefBrowserView> suggest_view_;
  CefRefPtr<CefOverlayController> suggest_controller_;
  bool suggest_visible_ = false;
  std::string suggest_items_json_;  // Last shown list (replay on page ready).
  int suggest_sel_ = -1;
  bool suggest_menu_ = false;       // Overlay currently shows the main menu.
  TabManager tab_manager_;
  std::map<int64_t, CefRefPtr<CefBrowserView>> tab_views_;
  bool window_created_ = false;
  bool telegram_panel_visible_ = false;
  bool close_started_ = false;
  int chrome_height_ = kChromeHeight;
  bool find_bar_open_ = false;
  /// The tab whose find session is running (0 when none).
  int64_t find_tab_id_ = 0;

  IMPLEMENT_REFCOUNTING(MainWindow);
};

}  // namespace odr

#endif  // ODRYSS_CEF_MAIN_WINDOW_H_
