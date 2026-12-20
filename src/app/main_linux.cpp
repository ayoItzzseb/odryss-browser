// ODRYSS - Linux entry point.
//
// NOTE: CEF on Linux does not ship a sandbox helper in the binary
// distribution; processes run unsandboxed on Linux (documented in
// SECURITY.md). The browser UI runs under the same Views framework code as
// Windows.
#include <ctime>

#include "app/app_context.h"
#include "app/odr_app.h"
#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "include/cef_version.h"
#include "platform/crash_handler.h"
#include "platform/paths.h"
#include "util/log.h"
#include "util/strings.h"

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

int RunOdryss(int argc, char* argv[]) {
  CefMainArgs main_args(argc, argv);

  // The app must exist before CefExecuteProcess so subprocesses register
  // the odrss scheme (OnRegisterCustomSchemes runs in every process).
  CefRefPtr<odr::OdryssApp> app = new odr::OdryssApp();
  {
    int exit_code = CefExecuteProcess(main_args, app, nullptr);
    if (exit_code >= 0) {
      return exit_code;  // Subprocess completed.
    }
  }

  if (!odr::AppContext::Create()) {
    std::fprintf(stderr, "ODRYSS could not initialize its profile directory.\n");
    return 1;
  }
  odr::AppContext::instance().timings().process_start_ms = NowMs();

  odr::InitLogging(odr::PathJoin(odr::GetLogsDir(), "odryss.log"),
                   odr::LogLevel::kInfo);
  ODRLOG_INFO("startup: ODRYSS %s (CEF %s)", ODRYSS_VERSION, CEF_VERSION);

  // Crash handler + unclean-shutdown marker (browser process only).
  odr::crash::InstallCrashHandler(odr::GetLogsDir());

  CefSettings settings;
  settings.multi_threaded_message_loop = false;
  CefString(&settings.cache_path) = odr::GetProfileDir();
  CefString(&settings.log_file) = odr::PathJoin(odr::GetLogsDir(), "cef.log");
  settings.log_severity = LOGSEVERITY_WARNING;
  settings.windowless_rendering_enabled = false;

  if (!CefInitialize(main_args, settings, app, nullptr)) {
    ODRLOG_ERROR("startup: CefInitialize failed");
    return 1;
  }

  CefRunMessageLoop();

  // Clean exit: clear the marker so the next start does not report a crash.
  odr::crash::MarkCleanShutdown();

  odr::AppContext::Destroy();
  CefShutdown();
  odr::ShutdownLogging();
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  return RunOdryss(argc, argv);
}
