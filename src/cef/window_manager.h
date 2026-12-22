// ODRYSS - Window manager: owns all open MainWindow instances, provides the
// chrome-UI event broadcast sink, and drives app shutdown when the last
// window closes.
#ifndef ODRYSS_CEF_WINDOW_MANAGER_H_
#define ODRYSS_CEF_WINDOW_MANAGER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "include/cef_request_context.h"

namespace odr {

class MainWindow;

class WindowManager {
 public:
  WindowManager();
  ~WindowManager();

  /// Creates a normal or private window. Returns the instance.
  /// NOTE: deliberately not named CreateWindow - winuser.h (via windows.h)
  /// defines CreateWindow/CreateWindowW as function-like preprocessor
  /// macros, which mangle any method with that name in UNICODE builds
  /// (warning C4003 -> error C2220, then bogus C2059/C2761 errors).
  MainWindow* CreateMainWindow(const std::string& start_url,
                               bool is_private = false,
                               bool restore_session = false,
                               int64_t restore_slot = 0);

  MainWindow* FindBySlot(int64_t slot);
  MainWindow* FocusedWindow();
  std::vector<MainWindow*> Windows();
  size_t Count() const;

  /// Called by MainWindow::OnWindowDestroyed.
  void OnWindowDestroyed(MainWindow* window);

  /// Broadcasts an event payload to every chrome UI surface.
  void BroadcastToChromeUI(const std::string& payload);

  /// Creates the incognito request context (no cache, no persistence).
  CefRefPtr<CefRequestContext> PrivateRequestContext();
  /// Isolated persistent context used only by the Telegram embedded panel.
  CefRefPtr<CefRequestContext> TelegramRequestContext();

  /// True when no windows remain (quit path).
  bool Empty() const;

 private:
  std::vector<CefRefPtr<MainWindow>> windows_;
  CefRefPtr<CefRequestContext> private_context_;
  CefRefPtr<CefRequestContext> telegram_context_;
  int64_t next_slot_ = 1;
};

}  // namespace odr

#endif  // ODRYSS_CEF_WINDOW_MANAGER_H_
