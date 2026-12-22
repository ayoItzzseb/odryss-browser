// ODRYSS - Client handler: one instance per browser (chrome UI surface or
// content tab). Implements the CefClient handler aggregation plus most
// per-browser callbacks inline (lifespan, load, display, keyboard, context
// menu, permissions, downloads, audio).
#ifndef ODRYSS_CEF_CLIENT_HANDLER_H_
#define ODRYSS_CEF_CLIENT_HANDLER_H_

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "cef/request_handler.h"
#include "include/cef_audio_handler.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_download_handler.h"
#include "include/cef_find_handler.h"
#include "include/cef_keyboard_handler.h"
#include "include/cef_permission_handler.h"
#include "include/wrapper/cef_message_router.h"

namespace odr {

class MainWindow;
class TabManager;
class BridgeHandler;

class ClientHandler : public CefClient,
                      public CefLifeSpanHandler,
                      public CefLoadHandler,
                      public CefDisplayHandler,
                      public CefKeyboardHandler,
                      public CefContextMenuHandler,
                      public CefPermissionHandler,
                      public CefDownloadHandler,
                      public CefFindHandler,
                      public CefAudioHandler {
 public:
  enum class Role { kChromeUI = 0, kContent = 1, kTelegram = 2 };

  ClientHandler(Role role, MainWindow* owner_window, int64_t tab_id,
                int64_t window_slot);
  ~ClientHandler() override;

  Role role() const { return role_; }
  int64_t tab_id() const { return tab_id_; }
  MainWindow* owner_window() { return owner_window_; }
  CefMessageRouterBrowserSide* router() { return router_.get(); }

  // ----- CefClient -----
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override {
    return this;
  }
  CefRefPtr<CefPermissionHandler> GetPermissionHandler() override {
    return this;
  }
  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override { return this; }
  CefRefPtr<CefFindHandler> GetFindHandler() override { return this; }
  CefRefPtr<CefAudioHandler> GetAudioHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override {
    return request_handler_;
  }
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId target_process,
                                CefRefPtr<CefProcessMessage> message) override;

  // ----- CefLifeSpanHandler -----
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  bool DoClose(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;
  bool OnBeforePopup(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                     int popup_id, const CefString& target_url,
                     const CefString& target_frame_name,
                     WindowOpenDisposition target_disposition,
                     bool user_gesture, const CefPopupFeatures& popupFeatures,
                     CefWindowInfo& windowInfo, CefRefPtr<CefClient>& client,
                     CefBrowserSettings& settings,
                     CefRefPtr<CefDictionaryValue>& extra_info,
                     bool* no_javascript_access) override;

  // ----- CefLoadHandler -----
  void OnLoadingStateChange(CefRefPtr<CefBrowser> browser, bool is_loading,
                            bool can_go_back, bool can_go_forward) override;
  void OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                   TransitionType transition_type) override;
  void OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                 int httpStatusCode) override;
  void OnLoadError(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                   ErrorCode errorCode, const CefString& errorText,
                   const CefString& failedUrl) override;

  // ----- CefDisplayHandler -----
  void OnAddressChange(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                       const CefString& url) override;
  void OnTitleChange(CefRefPtr<CefBrowser> browser,
                     const CefString& title) override;
  void OnFaviconURLChange(CefRefPtr<CefBrowser> browser,
                          const std::vector<CefString>& icon_urls) override;
  void OnLoadingProgressChange(CefRefPtr<CefBrowser> browser,
                               double progress) override;
  bool OnCursorChange(CefRefPtr<CefBrowser> browser, CefCursorHandle cursor,
                      cef_cursor_type_t type,
                      const CefCursorInfo& custom_cursor_info) override;

  // ----- CefKeyboardHandler -----
  bool OnPreKeyEvent(CefRefPtr<CefBrowser> browser, const CefKeyEvent& event,
                     CefEventHandle os_event,
                     bool* is_keyboard_shortcut) override;

  // ----- CefContextMenuHandler -----
  void OnBeforeContextMenu(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           CefRefPtr<CefContextMenuParams> params,
                           CefRefPtr<CefMenuModel> model) override;
  bool OnContextMenuCommand(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<CefFrame> frame,
                            CefRefPtr<CefContextMenuParams> params,
                            int command_id, EventFlags event_flags) override;
  void OnContextMenuDismissed(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame) override;

  // ----- CefPermissionHandler -----
  bool OnRequestMediaAccessPermission(
      CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
      const CefString& requesting_origin,
      uint32_t requested_permissions,
      CefRefPtr<CefMediaAccessCallback> callback) override;
  bool OnShowPermissionPrompt(CefRefPtr<CefBrowser> browser,
                              uint64_t prompt_id,
                              const CefString& requesting_origin,
                              uint32_t requested_permissions,
                              CefRefPtr<CefPermissionPromptCallback> callback)
      override;
  void OnDismissPermissionPrompt(
      CefRefPtr<CefBrowser> browser, uint64_t prompt_id,
      cef_permission_request_result_t result) override;

  // ----- CefFindHandler -----
  void OnFindResult(CefRefPtr<CefBrowser> browser, int identifier, int count,
                    const CefRect& selectionRect, int activeMatchOrdinal,
                    bool finalUpdate) override;

  // ----- CefDownloadHandler -----
  bool OnBeforeDownload(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefDownloadItem> download_item,
                        const CefString& suggested_name,
                        CefRefPtr<CefBeforeDownloadCallback> callback)
      override;
  void OnDownloadUpdated(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefDownloadItem> download_item,
                         CefRefPtr<CefDownloadItemCallback> callback) override;

  // ----- CefAudioHandler -----
  bool GetAudioParameters(CefRefPtr<CefBrowser> browser,
                         CefAudioParameters& params) override;
  void OnAudioStreamStarted(CefRefPtr<CefBrowser> browser,
                            const CefAudioParameters& params,
                            int channels) override;
  void OnAudioStreamPacket(CefRefPtr<CefBrowser> browser, const float** data,
                           int frames, int64_t pts) override;
  void OnAudioStreamStopped(CefRefPtr<CefBrowser> browser) override;
  void OnAudioStreamError(CefRefPtr<CefBrowser> browser,
                          const CefString& message) override;

  /// Resolves a pending permission prompt from the bridge.
  /// |allow| false dismisses. Returns true when the prompt was pending.
  bool ResolvePermissionPrompt(uint32_t prompt_id, bool allow,
                               uint32_t allowed_permissions);

  /// Resolves a prompt across every live ClientHandler (bridge path).
  static bool ResolvePermissionGlobally(uint32_t prompt_id, bool allow);

  struct PendingMedia {
    CefRefPtr<CefMediaAccessCallback> callback;
    std::string origin;
    uint32_t permissions = 0;
  };
  struct PendingPrompt {
    CefRefPtr<CefPermissionPromptCallback> callback;
    std::string origin;
    uint32_t permissions = 0;
    uint64_t cef_prompt_id = 0;
  };
  /// Pending prompt queues keyed by prompt id (owned by the bridge).
  std::map<uint32_t, PendingMedia>& pending_media() { return pending_media_; }
  std::map<uint32_t, PendingPrompt>& pending_prompts() {
    return pending_prompts_;
  }
  uint32_t NextPromptId() {
    static std::atomic<uint32_t> next_prompt_id{1};
    uint32_t id = 0;
    while (id == 0) {
      id = next_prompt_id.fetch_add(1, std::memory_order_relaxed);
    }
    return id;
  }

 private:
  /// Returns true only when the key was a browser shortcut that was handled
  /// (and so must not reach the page).
  bool HandleShortcut(CefRefPtr<CefBrowser> browser, int key_code,
                      uint32_t modifiers);
  void RecordFavicon(CefRefPtr<CefBrowser> browser, const std::string& page_url,
                     const std::vector<CefString>& icon_urls);

  Role role_;
  MainWindow* owner_window_;
  int64_t tab_id_;
  int64_t window_slot_;
  CefRefPtr<OdryssRequestHandler> request_handler_;
  BridgeHandler* bridge_handler_ = nullptr;
  CefRefPtr<CefMessageRouterBrowserSide> router_;
  std::map<uint32_t, PendingMedia> pending_media_;
  std::map<uint32_t, PendingPrompt> pending_prompts_;
  std::string last_page_url_;
  std::vector<CefString> last_favicon_candidates_;
  bool browser_valid_ = false;

  /// Registry of live handlers (for prompt resolution from the bridge).
  static std::vector<ClientHandler*>& LiveHandlers();
  static std::mutex live_mutex_;

  IMPLEMENT_REFCOUNTING(ClientHandler);
};

}  // namespace odr

#endif  // ODRYSS_CEF_CLIENT_HANDLER_H_
