// ODRYSS - CefApp implementation.
#include "app/odr_app.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/app_context.h"
#include "cef/main_window.h"
#include "cef/odr_scheme.h"
#include "cef/window_manager.h"
#include "extensions/extension_manager.h"
#include "platform/crash_handler.h"
#include "include/cef_command_line.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_message_router.h"
#include "settings/settings_service.h"
#include "storage/database.h"
#include "update/update_service.h"
#include "util/cef_task_util.h"
#include "util/log.h"

namespace odr {

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

}  // namespace

OdryssApp::OdryssApp() {
  CefMessageRouterConfig config;
  config.js_query_function = "odryssQuery";
  config.js_cancel_function = "odryssQueryCancel";
  renderer_router_ = CefMessageRouterRendererSide::Create(config);
}

void OdryssApp::OnBeforeCommandLineProcessing(
    const CefString& process_type, CefRefPtr<CefCommandLine> command_line) {
  ODRLOG_INFO("cmdline: process_type='%s' pid=%d", process_type.ToString().c_str(),
              static_cast<int>(getpid()));
  if (!process_type.empty()) {
    return;  // Only tune the browser process.
  }
  auto ctx = AppContext::TryInstance();

  // Hardware acceleration toggle (setting; verified on the diagnostics page).
  if (ctx && !ctx->settings()->GetBool(SettingsService::kHardwareAccel, true)) {
    command_line->AppendSwitch("disable-gpu");
    command_line->AppendSwitch("disable-gpu-compositing");
    ODRLOG_INFO("startup: hardware acceleration disabled by settings");
  }

  // Extensions are loaded via Chromium's native switch (EXTENSIONS.md).
  if (ctx) {
    std::string load = ctx->extensions()->CommandLineValue();
    if (!load.empty()) {
      command_line->AppendSwitchWithValue("load-extension", load);
      ODRLOG_INFO("startup: requesting %d extension folder(s) via --load-extension",
                  static_cast<int>(std::count(load.begin(), load.end(), ',')) + 1);
    }
  }
}

void OdryssApp::OnRegisterCustomSchemes(
    CefRawPtr<CefSchemeRegistrar> registrar) {
  // Standard + secure; internal pages behave like https origins. LOCAL,
  // CORS and FETCH options keep the chrome bootstrap's loader happy.
  bool added = registrar->AddCustomScheme(
      "odrss",
      CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE |
          CEF_SCHEME_OPTION_LOCAL | CEF_SCHEME_OPTION_CORS_ENABLED |
          CEF_SCHEME_OPTION_FETCH_ENABLED);
  ODRLOG_INFO("schemes: odrss registration %s in pid %d",
              added ? "OK" : "FAILED", static_cast<int>(getpid()));
}

void OdryssApp::OnContextInitialized() {
  auto& timings = AppContext::instance().timings();
  timings.cef_init_end_ms = NowMs();
  ODRLOG_INFO("startup: CEF initialized");

  RegisterOdryssScheme();

  // Broadcast sink: chrome UI surfaces of all windows.
  AppContext::instance().events().SetSink([](const std::string& payload) {
    if (AppContext::TryInstance() && AppContext::instance().windows()) {
      AppContext::instance().windows()->BroadcastToChromeUI(payload);
    }
  });

  // Background work (filter lists) off the UI thread.
  PostToUIThread([]() {
    if (AppContext::TryInstance()) {
      AppContext::instance().LoadBackgroundData();
    }
  });

  // Update system: the healthy-startup marker is written only after the
  // chrome UI main frame loads successfully (ClientHandler::OnLoadEnd). Run
  // automatic checks on a self-rescheduling timer (15s after launch, then
  // every 6 hours; the service additionally throttles itself).
  struct UpdateRepeater {
    static void Tick() {
      if (!AppContext::TryInstance()) return;
      AppContext::instance().updates()->CheckNow(false);
      PostToUIThreadDelayed(&UpdateRepeater::Tick, 6LL * 60 * 60 * 1000);
    }
  };
  PostToUIThreadDelayed(&UpdateRepeater::Tick, 15000);

  // Periodic sleep-policy timer (self-rescheduling).
  struct SleepRepeater {
    static void Tick() {
      if (!AppContext::TryInstance()) return;
      for (MainWindow* w : AppContext::instance().windows()->Windows()) {
        w->tabs()->EvaluateAutoSleep();
      }
      PostToUIThreadDelayed(&SleepRepeater::Tick, 30000);
    }
  };
  PostToUIThreadDelayed(&SleepRepeater::Tick, 30000);

  // Crash recovery: the running marker from the previous run is still on
  // disk, so that run ended abruptly. Restore its session even when the
  // "restore session" setting is off, and let the chrome UI explain why.
  const bool recovered = crash::PreviousRunCrashed();
  if (recovered) {
    ODRLOG_WARN(
        "startup: previous run did not exit cleanly; restoring its session");
    AppContext::instance().SetCrashRestoreNotice(true);
  }

  // Restore every saved window slot, not just the first. Private windows are
  // deliberately excluded from session persistence.
  bool restore = recovered || AppContext::instance().settings()->GetBool(
                                  SettingsService::kRestoreSession, true);
  const std::string start_url = AppContext::instance().InternalPageUrl("start");
  WindowManager* windows = AppContext::instance().windows();
  int restored_windows = 0;
  if (restore && AppContext::instance().db()) {
    std::vector<int64_t> saved_slots;
    {
      auto slots = AppContext::instance().db()->Prepare(
          "SELECT DISTINCT window_slot FROM session_tabs WHERE is_private=0 "
          "ORDER BY window_slot ASC");
      while (slots.Step() == 100) {
        const int64_t slot = slots.ColumnInt(0);
        if (slot > 0) saved_slots.push_back(slot);
      }
    }
    for (int64_t slot : saved_slots) {
      if (windows->CreateMainWindow(start_url, false, true, slot)) {
        ++restored_windows;
      }
    }
  }
  if (restored_windows == 0) {
    windows->CreateMainWindow(start_url, false, restore);
  }

  // Test/QA hook: ODRYSS_TEST_CRASH=<access-violation|terminate|abort|
  // throw> deliberately crashes this process once the window is up
  // (scripts/test-crash.ps1). Never set in normal use.
  const char* test_crash = std::getenv("ODRYSS_TEST_CRASH");
  if (test_crash && *test_crash) {
    std::string kind(test_crash);
    ODRLOG_INFO("startup: ODRYSS_TEST_CRASH=%s armed", test_crash);
    PostToUIThreadDelayed(
        [kind]() {
          ODRLOG_INFO("test: triggering a '%s' crash on purpose", kind.c_str());
          crash::TriggerCrashForTesting(kind.c_str());
        },
        5000);
  }
}

void OdryssApp::OnBeforeChildProcessLaunch(
    CefRefPtr<CefCommandLine> command_line) {
  // Subprocesses inherit everything they need; logging kept quiet there.
}

void OdryssApp::OnContextCreated(CefRefPtr<CefBrowser> browser,
                                 CefRefPtr<CefFrame> frame,
                                 CefRefPtr<CefV8Context> context) {
  // Renderer-side message router for internal pages.
  renderer_router_->OnContextCreated(browser, frame, context);
}

bool OdryssApp::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                         CefRefPtr<CefFrame> frame,
                                         CefProcessId target_process,
                                         CefRefPtr<CefProcessMessage> message) {
  return renderer_router_->OnProcessMessageReceived(browser, frame,
                                                    target_process, message);
}

}  // namespace odr
