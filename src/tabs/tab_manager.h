// ODRYSS - Tab manager (one instance per browser window).
//
// Owns the tab list, drives the sleeping policy, persists the session for
// restore, and publishes events to the chrome UI.
#ifndef ODRYSS_TABS_TAB_MANAGER_H_
#define ODRYSS_TABS_TAB_MANAGER_H_

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_cookie.h"
#include "include/views/cef_browser_view.h"
#include "tabs/tab.h"

namespace odr {

class TabManager {
 public:
  /// View factory: creates (and attaches) the BrowserView for a new tab.
  /// Returns the view; browser becomes available asynchronously via
  /// OnTabBrowserReady().
  using ViewFactory = std::function<CefRefPtr<CefBrowserView>(
      Tab* tab, const std::string& url, CefRefPtr<CefRequestContext> context)>;

  /// Event callback: serialized JSON event name/payload pair for the UI.
  using EventFn = std::function<void(const std::string& name,
                                     const std::string& payload)>;

  explicit TabManager(int64_t window_slot, bool is_private_window);

  void SetViewFactory(ViewFactory factory);
  void SetEventFn(EventFn fn);
  void SetRequestContext(CefRefPtr<CefRequestContext> context);
  CefRefPtr<CefRequestContext> request_context() const {
    return request_context_;
  }
  /// Cookie manager of this window's context (global for normal windows).
  CefRefPtr<CefCookieManager> request_context_for_cookies() const;

  // ----- Lifecycle -----
  /// Creates a tab; when |activate| the tab becomes active immediately.
  /// |switch_to| controls background creation (Ctrl+click, popups).
  Tab* CreateTab(const std::string& url, bool activate, bool pinned,
                 const std::string& title = "");
  void CloseTab(int64_t tab_id, bool force = false);
  void CloseAllTabs();
  void ActivateTab(int64_t tab_id);
  Tab* ActiveTab();
  int64_t ActiveTabId() const { return active_id_; }

  // ----- Sleeping -----
  /// Puts a tab to sleep (browser closed, URL retained).
  bool SleepTab(int64_t tab_id);
  /// Wakes a sleeping tab (recreates its browser).
  bool WakeTab(int64_t tab_id);
  /// Applies the configured auto-sleep policy; called on a timer.
  void EvaluateAutoSleep();
  int64_t AutoSleepTimeoutMs() const;  // <=0 disables auto sleep.
  bool AutoSleepEnabled() const;

  // ----- Reordering / pinning -----
  bool PinTab(int64_t tab_id, bool pinned);
  bool DuplicateTab(int64_t tab_id);
  bool ReorderTab(int64_t tab_id, int new_position);
  /// Reopens the most recently closed tab. Returns true when restored.
  bool ReopenClosedTab();
  void SetExcludedFromSleep(int64_t tab_id, bool excluded);

  // ----- Callbacks from CEF handlers -----
  void OnTabBrowserReady(int64_t tab_id, CefRefPtr<CefBrowserView> view,
                         CefRefPtr<CefBrowser> browser);
  void OnTabBrowserClosed(int64_t tab_id);
  void OnTabTitleChanged(int64_t tab_id, const std::string& title);
  void OnTabUrlChanged(int64_t tab_id, const std::string& url);
  void OnTabFavicon(int64_t tab_id, const std::string& favicon_url);
  void OnTabLoadingState(int64_t tab_id, bool loading, bool can_back,
                         bool can_forward);
  void OnTabAudioState(int64_t tab_id, bool playing);
  void OnTabLoadProgress(int64_t tab_id, int progress);
  void OnTabLoadError(int64_t tab_id, const std::string& failed_url,
                      int error_code, const std::string& error_text);

  // ----- Queries -----
  std::vector<Tab*> Tabs();
  Tab* Find(int64_t tab_id);
  size_t Count() const;

  // ----- Session -----
  void PersistSession();
  /// Restores the session saved for this window slot. Returns tab count.
  int RestoreSession(bool restore_enabled);
  /// Marks the window as closing. Tabs destroyed by the window teardown must
  /// not overwrite the session that CanClose() just saved with an empty one.
  void BeginWindowClose() { suppress_persist_ = true; }

  // ----- Favicon lookup for UI -----
  std::string FaviconPathFor(const std::string& host);

 private:
  struct ClosedTab {
    std::string url;
    std::string title;
    bool pinned = false;
  };

  struct Slot {
    int64_t id;
    std::unique_ptr<Tab> tab;
    CefRefPtr<CefBrowserView> view;
    CefRefPtr<CefBrowser> browser;
    bool closing_for_sleep = false;
    bool wake_after_sleep = false;
  };

  Slot* FindSlot(int64_t tab_id);
  void BroadcastTabList();
  void BroadcastTabEvent(const std::string& name, const Slot& slot);
  std::string TabJson(const Slot& slot) const;
  int64_t NextTabId();
  void DetachView(Slot* slot);  // Removes view from window via factory hook.

  int64_t window_slot_;
  bool is_private_window_;
  CefRefPtr<CefRequestContext> request_context_;
  ViewFactory view_factory_;
  EventFn event_fn_;
  std::vector<Slot> slots_;
  std::deque<ClosedTab> closed_tabs_;
  int64_t active_id_ = 0;
  int64_t next_id_ = 1;
  bool suppress_persist_ = false;
};

}  // namespace odr

#endif  // ODRYSS_TABS_TAB_MANAGER_H_
