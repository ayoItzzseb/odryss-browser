// ODRYSS - crash handler + unclean-shutdown detection.
//
// Two related safety features:
//
//   1. If the browser process crashes (unhandled SEH exception, uncaught C++
//      exception / std::terminate, abort), a minidump is written to
//      <logs_dir>\crash-<timestamp>.dmp and a small text record to
//      <logs_dir>\crash-pending.txt (exception code, faulting module+offset,
//      dump path). Diagnostics surfaces the last crash record.
//
//   2. A "session.running" marker is created at startup and removed only on a
//      clean shutdown. If it is still there on the next start, the previous
//      run crashed or was killed: the session is restored even when the
//      "restore session" setting is off, and the chrome UI tells the user.
#ifndef ODRYSS_PLATFORM_CRASH_HANDLER_H_
#define ODRYSS_PLATFORM_CRASH_HANDLER_H_

#include <string>

namespace odr {
namespace crash {

struct CrashRecord {
  bool found = false;
  std::string time;       // UTC, e.g. 2026-12-16T10:11:12Z
  std::string kind;       // unhandled-exception | terminate | abort
  std::string code;       // e.g. 0xC0000005
  std::string address;    // e.g. odryss.dll+0x1A2B3 (or raw 0x...)
  std::string dump_path;  // minidump file, may be empty if dumping failed
};

/// Installs the crash handler and creates the running marker in |logs_dir|.
/// Returns true when the PREVIOUS run did not shut down cleanly (the running
/// marker was still present). Call once in the browser process after logging
/// has been initialized. Subprocesses must not call this.
bool InstallCrashHandler(const std::string& logs_dir);

/// True when the run before this one ended without a clean shutdown.
bool PreviousRunCrashed();

/// Removes the running marker. Call after a normal message-loop exit.
void MarkCleanShutdown();

/// Reads <logs_dir>\crash-pending.txt (the most recent crash record).
CrashRecord ReadLastCrash(const std::string& logs_dir);

/// Test/QA hook behind ODRYSS_TEST_CRASH=<kind>: deliberately crashes the
/// current process through the installed handler ("access-violation",
/// "terminate", or "abort"). Never called unless the environment asks for it.
void TriggerCrashForTesting(const char* kind);

}  // namespace crash
}  // namespace odr

#endif  // ODRYSS_PLATFORM_CRASH_HANDLER_H_
