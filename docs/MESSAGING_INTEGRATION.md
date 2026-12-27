# Telegram and Signal integrations

ODRYSS now includes a Telegram side panel and an internal Signal page. Telegram loads Telegram's hosted web client in a separate CEF request context. Signal uses the unofficial `signal-cli` project as a child process over JSON-RPC standard input and output. ODRYSS does not bundle `signal-cli`, and it has no official Signal web client.

The messaging features shipped in v0.9.13. This document is their implementation and manual-validation reference, not evidence that every supported OS, CEF build, Telegram account, or linked Signal account has been exercised. Check the current release notes and test-results record for release-specific validation; the old v0.9.12 draft warning no longer applies.

## Telegram side panel

The main window has a menu command named **Telegram side panel**. It opens Telegram Web at `https://web.telegram.org/a/` in a browser view beside the active tab. The panel is lazy-created and retained by its normal window.

The Telegram view uses a dedicated persistent request context at `<profile>/apps/telegram`. It does not share ordinary-tab cookies or browsing history. Private windows cannot open the panel. The handler does not install the ODRYSS JavaScript bridge and does not record Telegram navigation as ordinary history.

Top-level navigation is limited to HTTPS hosts beneath `telegram.org` and `telegram.me`, plus `t.me`. URL user information, encoded host names, backslashes, and nonstandard ports are rejected. A user-initiated external HTTP(S) destination opens in an ordinary tab. Redirects to external sites are blocked. Popups are canceled; an intentional Telegram URL loads in the panel, and an intentional external web URL opens in a normal tab.

Telegram notifications, camera, and microphone are denied by default. The Settings page has separate Telegram controls for those permissions. Display capture is not granted. Telegram downloads use a one-off Save As prompt and are not added to the browser's ordinary download records.

Telegram's hosted web client and its servers remain third-party software and services. Telegram account security, service-worker notifications, voice/video calls, display scaling, sleep/wake behavior, filtering, and download handling require testing with the actual supported CEF builds.

## Signal page

Choose **Signal (unofficial)** from the main menu to open the internal `odrss://signal` page. The page talks to the browser process through the ODRYSS bridge. ODRYSS starts the configured local launcher and connects to its JSON-RPC standard input/output; it does not create an HTTP or TCP listener.

Install a compatible `signal-cli` distribution separately. On Windows, the JVM distribution normally provides `bin\\signal-cli.bat`; ODRYSS accepts `.exe`, `.bat`, and `.cmd` launchers. Batch launchers are invoked through the Windows system `cmd.exe` with delayed expansion disabled, and the launcher/data paths are quoted. Because `cmd.exe` expands percent-delimited variables before running a batch file, configured batch-launcher paths and the ODRYSS profile path must not contain `%`. ODRYSS searches `PATH` for `signal-cli.exe` and then `signal-cli.bat` on Windows. You can also set the full path in **Settings → Signal integration**. The child is started with `--data-dir <profile>/apps/signal-cli jsonRpc`. Windows launchers are placed in a kill-on-close Job Object so the JVM child is terminated when ODRYSS stops the service. On POSIX systems, ODRYSS sets the data directory permissions to owner-only (`0700`). On Windows, the folder uses the profile directory's inherited ACLs.

The current upstream `signal-cli` 0.14.x JVM distribution requires Java 25 or later. Check the release notes for the exact requirement of the version you install: [signal-cli](https://github.com/AsamK/signal-cli).

The current page supports these operations:

- Create a linked-device pairing URI and render it as a QR code using a bundled local QR encoder. The URI stays in page memory; copying it to the clipboard is an explicit action.
- Finish device linking after the user scans the QR code from Signal on the primary phone.
- List linked accounts, contacts, and groups.
- Send direct or group text messages, up to 4,000 characters.
- Poll for received text messages. Received text is queued in memory only, capped at 1,000 messages and 16 KiB per message. The UI keeps at most 300 message rows visible.

Messages and contact names are inserted as text, not HTML. ODRYSS does not add Signal message bodies to browser history or logs. `signal-cli` maintains its own account data in the dedicated directory. Keep the profile private and use the official Signal device-management controls to unlink this browser when needed.

Calls, attachments, reactions, edits/deletes, disappearing-message controls, secure backup, and full delivery/read state are not implemented. ODRYSS does not register a new primary Signal phone account. The integration is an unofficial linked-device client and may stop working when Signal's services or `signal-cli` change. Review `signal-cli`'s license and dependency terms before distributing it; ODRYSS currently leaves the executable unbundled.

## Implementation and test locations

Telegram navigation decisions live in `src/cef/telegram_policy.*`. The view and request context are managed from `src/cef/main_window.*` and `src/cef/window_manager.*`. Its dedicated handler and request policy are in `src/cef/client_handler.*` and `src/cef/request_handler.cpp`.

Signal's stdio child-process wrapper and JSON-RPC service are in `src/messaging/signal_rpc_process.*` and `src/messaging/signal_service.*`. The internal bridge methods are implemented in `src/bridge/bridge_api.cpp`. The UI sources are under `ui/signal/`; `signal.js` is generated from `signal.ts`, and `qrcode.js` includes its license notice in `QRCODE-LICENSE.txt`.

The CEF-free unit suite includes Telegram navigation-policy tests and Signal process failure/framing tests. The headless UI suite covers Signal menu wiring, plain-text rendering, pairing URI handling, and bridge calls. Run the UI suite with:

```sh
cd tests/ui
npm ci
npm test
```

A complete application build requires the repository's CEF 158 distribution in `third_party/cef`. The sandbox validation completed TypeScript compilation earlier, but did not run a full CEF build or link a real Signal account.

## Manual release gates

Run and record the messaging checks in `tests/manual/MANUAL_TESTS.md` on supported Windows and Linux builds before release. At minimum, verify Telegram's login persistence and private-window separation, external navigation and redirect handling, popup and permission behavior, download prompts, and panel resize/focus. For Signal, test executable discovery and failure handling, local QR linking, direct and group text send/receive, process shutdown, profile-directory permissions, and absence of message or pairing data in logs and history.

## References

- [Signal linked devices](https://support.signal.org/hc/en-us/articles/360007320551-Linked-Devices)
- [`signal-cli` project](https://github.com/AsamK/signal-cli)
- [`signal-cli` JSON-RPC manual](https://github.com/AsamK/signal-cli/blob/master/man/signal-cli-jsonrpc.5.adoc)
- [Telegram FAQ](https://telegram.org/faq)
- [CEF 158 request contexts](https://cef-builds.spotifycdn.com/docs/158.0/classCefRequestContext.html)
- [CEF 158 permission handler](https://cef-builds.spotifycdn.com/docs/158.0/classCefPermissionHandler.html)
