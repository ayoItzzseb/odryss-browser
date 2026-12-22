// ODRYSS - Window manager implementation.
#include "cef/window_manager.h"

#include <functional>
#include <mutex>

#include "include/cef_app.h"
#include "include/cef_task.h"
#include "app/app_context.h"
#include "cef/main_window.h"
#include "platform/paths.h"
#include "util/cef_task_util.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {
std::mutex g_quit_mutex;
bool g_quit_scheduled = false;
}  // namespace

WindowManager::WindowManager() = default;

WindowManager::~WindowManager() = default;

MainWindow* WindowManager::CreateMainWindow(const std::string& start_url,
                                            bool is_private,
                                            bool restore_session,
                                            int64_t restore_slot) {
  int64_t slot = restore_slot > 0 ? restore_slot : next_slot_++;
  if (slot >= next_slot_) next_slot_ = slot + 1;
  auto window = CefRefPtr<MainWindow>(new MainWindow(slot, is_private));
  MainWindow* raw = window.get();
  windows_.push_back(window);
  if (is_private && !private_context_) {
    private_context_ = PrivateRequestContext();
  }
  CefRefPtr<CefRequestContext> ctx =
      is_private ? private_context_ : CefRequestContext::GetGlobalContext();
  raw->tabs()->SetRequestContext(ctx);
  raw->Create(start_url, restore_session);
  ODRLOG_INFO("window: created (slot=%lld, private=%d)",
              static_cast<long long>(slot), is_private ? 1 : 0);
  return raw;
}

MainWindow* WindowManager::FindBySlot(int64_t slot) {
  for (const auto& w : windows_) {
    if (w->slot() == slot) return w.get();
  }
  return nullptr;
}

MainWindow* WindowManager::FocusedWindow() {
  if (windows_.empty()) return nullptr;
  return windows_.back().get();
}

std::vector<MainWindow*> WindowManager::Windows() {
  std::vector<MainWindow*> out;
  for (const auto& w : windows_) out.push_back(w.get());
  return out;
}

size_t WindowManager::Count() const { return windows_.size(); }

void WindowManager::OnWindowDestroyed(MainWindow* window) {
  for (auto it = windows_.begin(); it != windows_.end(); ++it) {
    if (it->get() == window) {
      windows_.erase(it);
      break;
    }
  }
  ODRLOG_INFO("window: destroyed (%zu remain)", windows_.size());
  if (windows_.empty()) {
    std::lock_guard<std::mutex> lock(g_quit_mutex);
    if (!g_quit_scheduled) {
      g_quit_scheduled = true;
      // Defer to the next UI-loop turn so the destruction finishes cleanly.
      PostToUIThread([]() { CefQuitMessageLoop(); });
    }
  }
}

void WindowManager::BroadcastToChromeUI(const std::string& payload) {
  // ExecuteJavaScript on each chrome UI browser.
  for (const auto& w : windows_) {
    CefRefPtr<CefBrowser> chrome = w->ChromeBrowser();
    if (chrome && chrome->GetMainFrame()) {
      std::string js =
          "window.odryss && window.odryss._onEvent && "
          "window.odryss._onEvent(" + payload + ");";
      chrome->GetMainFrame()->ExecuteJavaScript(js, "", 0);
    }
  }
}

CefRefPtr<CefRequestContext> WindowManager::PrivateRequestContext() {
  CefRequestContextSettings settings;
  CefString(&settings.cache_path) = "";  // No disk cache: fully in-memory.
  return CefRequestContext::CreateContext(settings, nullptr);
}

CefRefPtr<CefRequestContext> WindowManager::TelegramRequestContext() {
  if (telegram_context_) return telegram_context_;
  if (!AppContext::TryInstance()) return nullptr;
  const std::string cache_dir =
      PathJoin(AppContext::instance().profile_dir(), "apps/telegram");
  if (!CreateDirRecursive(cache_dir)) {
    ODRLOG_ERROR("telegram: isolated cache directory unavailable");
    return nullptr;
  }
  CefRequestContextSettings settings;
  CefString(&settings.cache_path) = cache_dir;
  settings.persist_session_cookies = true;
  telegram_context_ = CefRequestContext::CreateContext(settings, nullptr);
  return telegram_context_;
}

bool WindowManager::Empty() const { return windows_.empty(); }

}  // namespace odr
