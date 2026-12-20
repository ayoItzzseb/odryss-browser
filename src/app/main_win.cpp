// ODRYSS - Windows client module (CEF bootstrap model, sandbox enabled).
//
// CEF 158 (Chrome runtime era; documented for M138+) no longer ships the
// cef_sandbox static library with binary distributions. The supported way
// to keep the Chromium sandbox ENABLED is the bootstrap model:
//
//   * this client is built as odryss.dll exporting RunWinMain;
//   * CEF's bootstrap.exe creates the sandbox information object in its own
//     process, loads odryss.dll from its directory and calls RunWinMain,
//     passing the sandbox handle in;
//   * the build copies bootstrap.exe to odryss.exe, so odryss.exe loads
//     odryss.dll by name (bootstrap's default module = exe basename);
//   * the process model is unchanged: odryss.exe is the browser process and
//     every CEF subprocess (--type=...); bootstrap re-enters this DLL for
//     subprocesses and CefExecuteProcess() handles them.
//
// SECURITY: the sandbox handle from bootstrap.exe is REQUIRED here. Without
// it CEF would run with the sandbox disabled, so a null handle aborts with
// an explicit error instead of silently degrading protection.
#include <windows.h>

#include <ctime>

#include "app/app_context.h"
#include "app/odr_app.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_command_line.h"
#include "include/cef_sandbox_win.h"
#include "include/cef_version.h"
#include "platform/crash_handler.h"
#include "platform/paths.h"
#include "util/log.h"
#include "util/strings.h"

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

// bootstrap.exe does not carry a per-monitor DPI-awareness manifest; the
// Chromium runtime sets DPI awareness itself, but doing it explicitly (via
// the API, no manifest required) keeps window scaling correct before CEF
// initializes and the main window is created.
void EnablePerMonitorDpi() {
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (!user32) {
    return;
  }
  using SetCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
  auto set_ctx = reinterpret_cast<SetCtxFn>(
      GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
  if (set_ctx) {
    set_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  }
}

int RunOdryss(HINSTANCE hInstance, void* sandbox_info) {
  if (!sandbox_info) {
    // Launched without the bootstrap executable - the sandbox cannot be
    // initialized. Refuse to run rather than degrade silently.
    MessageBoxA(nullptr,
                "ODRYSS must be started via odryss.exe (the CEF bootstrap "
                "launcher next to odryss.dll). Running the module directly "
                "would disable the Chromium sandbox.",
                "ODRYSS", MB_ICONERROR);
    return 1;
  }

  CefMainArgs main_args(hInstance);

  // Forward the sandbox handle created by bootstrap.exe to both entry
  // points, exactly like CefScopedSandboxInfo did in the static-lib era.
  void* sandbox_handle = sandbox_info;

  // The app must exist before CefExecuteProcess so subprocesses register
  // the odrss scheme (OnRegisterCustomSchemes runs in every process).
  CefRefPtr<odr::OdryssApp> app = new odr::OdryssApp();
  {
    int exit_code = CefExecuteProcess(main_args, app, sandbox_handle);
    if (exit_code >= 0) {
      return exit_code;  // Subprocess completed.
    }
  }

  // AppContext must be created before CefInitialize for settings/switches.
  if (!odr::AppContext::Create()) {
    MessageBoxA(nullptr, "ODRYSS could not initialize its profile directory.",
                "ODRYSS", MB_ICONERROR);
    return 1;
  }
  odr::AppContext::instance().timings().process_start_ms = NowMs();

  odr::InitLogging(odr::PathJoin(odr::GetLogsDir(), "odryss.log"),
                   odr::LogLevel::kInfo);
  ODRLOG_INFO("startup: ODRYSS %s (CEF %s)", ODRYSS_VERSION, CEF_VERSION);

  // Crash handler + unclean-shutdown marker (browser process only; every
  // subprocess returned from CefExecuteProcess above).
  odr::crash::InstallCrashHandler(odr::GetLogsDir());

  CefSettings settings;
  settings.multi_threaded_message_loop = false;
  settings.no_sandbox = false;  // SECURITY: sandbox always on.
  CefString(&settings.cache_path) = odr::GetProfileDir();
  CefString(&settings.log_file) =
      odr::PathJoin(odr::GetLogsDir(), "cef.log");
  settings.log_severity = LOGSEVERITY_WARNING;
  settings.windowless_rendering_enabled = false;

  if (!CefInitialize(main_args, settings, app, sandbox_handle)) {
    ODRLOG_ERROR("startup: CefInitialize failed");
    return 1;
  }

  CefRunMessageLoop();

  // The message loop returned normally: this run shut down cleanly, so the
  // next start must not claim a crash.
  odr::crash::MarkCleanShutdown();

  odr::AppContext::Destroy();
  CefShutdown();
  odr::ShutdownLogging();
  return 0;
}

}  // namespace

// Exported per include/cef_sandbox_win.h (extern "C", dllexport). Called by
// bootstrap.exe for the browser process AND for every CEF subprocess.
int RunWinMain(HINSTANCE hInstance, LPWSTR lpCmdLine, int nCmdShow,
               void* sandbox_info, cef_version_info_t* version_info) {
  (void)lpCmdLine;
  (void)nCmdShow;
  (void)version_info;  // bootstrap already validated the CEF version.
  return RunOdryss(hInstance, sandbox_info);
}
