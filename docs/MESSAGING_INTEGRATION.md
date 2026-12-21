# Telegram and Signal integration plan

ODRYSS is a native C++17 browser built on CEF 158, not Electron. The safest first implementation is a Telegram `CefBrowserView` in a dedicated persistent request context and a button that opens the official Signal Desktop app as a separate process. A custom Signal client would be a separate, high-maintenance project; it should not be presented as supported until its protocol, storage, licensing, and security work is complete.

## Recommended architecture for this codebase

Telegram can run the official hosted web client in a CEF view. Give it a request context whose cache path is separate from ODRYSS's ordinary profile. Keep that view outside `TabManager`, so Telegram URLs, message titles, cookies, downloads, and private-window state do not silently inherit the normal browsing model. The Telegram view must not expose ODRYSS's native bridge to remote page code.

Signal has no official web client. Signal's official desktop app is a linked device, and Signal says linked-device communication is private like communication on the phone. Use that app as the default Signal experience. Launch it independently; do not try to fold its Electron window into a CEF child window.

If a fully integrated Signal panel becomes a firm requirement, prototype a separate local service process around `signal-cli` and a browser-owned local UI. Use its JSON-RPC standard-input/output mode rather than a listening HTTP server. This remains an unofficial client implementation and requires ongoing protocol compatibility, feature, security, and license work. A local process can keep app state on the user's computer, but Signal messaging still connects to Signal's service. It cannot provide Signal messaging with no Signal-server connection. [1] [2] [3]

## Architecture choices

| Approach | Fit for ODRYSS | Benefits | Main costs and risks |
| --- | --- | --- | --- |
| Telegram Web A/K in its own CEF view | Recommended for Telegram | Uses the Telegram-hosted client; CEF already creates browser views and request contexts; no account credentials in ODRYSS's global browser profile. | Notifications, call permissions, popups, service workers, privacy filters, and login persistence need CEF-specific testing. Telegram cloud chats are not end-to-end encrypted; Secret Chats are device-specific. [4] [5] |
| Official Signal Desktop launched as a separate app | Recommended for Signal v1 | Uses Signal's maintained linked-device client and its existing pairing and protocol handling. ODRYSS need not store Signal keys or decrypted message content. [1] [6] | It is a separate window, not an embedded sidebar. The user must install Signal Desktop. |
| `signal-cli` JSON-RPC plus an ODRYSS-owned local UI | Optional research prototype | Can link as a secondary device; JSON-RPC can run over process standard input/output, keeping the interface local to ODRYSS. [2] [3] | `signal-cli` is unofficial and says it is primarily intended for server notifications. It must track Signal server changes. ODRYSS would own the UX, decrypted message handling, local storage, key protection, media, notifications, updates, and compatibility tests. Its GPL-3.0 license needs a distribution review. |
| Fork or rehost Signal Desktop's frontend inside CEF | Not recommended | Starts from the official client's UI and feature code. | Signal Desktop is an Electron application licensed AGPL-3.0. Its UI relies on Electron/native interfaces, so it is not a drop-in CEF page. Maintaining a fork and distributing a combined product raises substantial integration and licensing work. [6] |
| Direct `libsignal` integration | Not recommended | Low-level access to Signal protocol libraries. | Signal says use outside Signal is unsupported and APIs/implementations may change. This does not provide the complete Signal client, account provisioning, message service, storage, or UI. The repository is AGPL-3.0. [7] |
| Reparent Signal Desktop's OS window into the browser | Not recommended | Superficially resembles an embedded panel. | Couples ODRYSS to another process's native-window lifecycle and platform APIs. Focus, resizing, single-instance behavior, display scaling, crashes, and upgrades can break independently. It does not create an in-process or supported integration. |

The hosted Telegram Web K source tree is GPL-3.0. Loading Telegram's hosted site avoids bundling that source tree; bundling or modifying it requires its own license review. [5]

## Telegram implementation plan

1. Add a messaging-panel owner beside `MainWindow`, rather than treating the web app as an ordinary tab. Extend the content layout with a horizontal row containing the active tab and a resizable, hideable panel. Preserve the existing chrome strip above it.
2. Create and retain a dedicated `CefRequestContext`. Store it under the existing CEF profile root at a distinct path such as `profile/apps/telegram`. Set `cache_path` and `persist_session_cookies`. Do not share it with global tabs. For private windows, either disable the panel or create a separate in-memory context that is destroyed when the private window closes. CEF documents per-context cache paths and session-cookie persistence. [8]
3. Create the Telegram view with `CefBrowserView::CreateBrowserView`, using a dedicated client/handler role. Do not use `ClientHandler::Role::kContent` unchanged: it records browsing history, participates in standard tab lifecycle, and routes popups into global-context tabs. Do not provide the ODRYSS bridge to remote Telegram frames.
4. Define an HTTPS navigation policy for Telegram. Keep the top-level web client on approved Telegram origins. Intercept external links and open them in a normal tab only after a user gesture. Reject `javascript:`, `data:`, `file:`, and other unexpected top-level schemes. Route popups into a Telegram-context view or externalize them deliberately; never let them fall back to ODRYSS's global context by accident.
5. Keep permission grants separate from the browser's ordinary per-origin records. Start with notifications, microphone, and camera denied. Ask at the requesting origin and persist only explicit per-service choices. Screen sharing must require a fresh user action. The current code already prompts for media and notification permissions, but those choices are shared in the browser-wide permission service. CEF exposes media and general permission callbacks for custom handling. [9]
6. Verify Chromium's notification permission, service-worker push delivery, and the operating-system notification surface separately. Permission to use `Notification` does not by itself prove that background push wakes a hidden or closed CEF view or that notifications reach the desktop.
7. Audit filter-list behavior and downloads in the new context. If a filter rule breaks Telegram, add a narrow, documented, service-specific exception rather than disabling filtering for all sites. Keep media downloads subject to the existing download confirmation and safe-path rules.
8. Add an unread indicator and panel keyboard-focus handling only after navigation, permission, and profile isolation are working. Do not send chat contents or account identifiers to logs, browser history, or update diagnostics.

### Telegram CEF starter code

This is an integration sketch using APIs and naming patterns present in ODRYSS. The caller must create directories and views on the CEF browser UI thread after CEF initialization. `profile_cache_root` must be the configured CEF profile/cache root, and the request-context path must remain beneath its common parent. Retain the returned context for the panel's lifetime.

```cpp
CefRefPtr<CefRequestContext> CreateTelegramContext(
    const std::string& profile_cache_root) {
  const std::string cache_path =
      PathJoin(profile_cache_root, "apps/telegram");
  CreateDirRecursive(cache_path);

  CefRequestContextSettings settings;
  CefString(&settings.cache_path) = cache_path;
  settings.persist_session_cookies = true;
  return CefRequestContext::CreateContext(settings, nullptr);
}

CefRefPtr<CefBrowserView> CreateTelegramBrowserView(
    CefRefPtr<CefClient> telegram_client,
    CefRefPtr<CefRequestContext> telegram_context,
    CefRefPtr<CefBrowserViewDelegate> telegram_delegate) {
  return CefBrowserView::CreateBrowserView(
      telegram_client,
      "https://web.telegram.org/a/",
      CefBrowserSettings(),
      nullptr,
      telegram_context,
      telegram_delegate);
}
```

The snippet creates an isolated persistent context and view. It does not implement the panel layout, navigation policy, notification delivery, permission namespacing, popup routing, or service-specific filter handling. Those pieces are part of the feature, not optional polish.

## Signal implementation choices

### Phase 1: launch the official Signal app

Add a “Signal” command that starts the separately installed official app through a platform process-launch helper. Resolve an executable or registered app identity without invoking a shell. Do not pass message contents, account IDs, or credentials as command-line arguments. Do not reparent its window. This keeps Signal state and its UI under the official app's own storage and update lifecycle. Signal Desktop links with an Android or iOS primary device. [1] [6]

### Phase 2: optional `signal-cli` proof of concept

Only proceed if the team accepts ownership of a non-official client and its maintenance. Run `signal-cli` as a child process under the current user, with a dedicated app-data directory. Use its documented `jsonRpc` command over stdin/stdout. Do not expose its API on a TCP or HTTP listener to a web renderer.

A link flow sends one JSON object per line to the child and reads one response per line. The returned link URI should be rendered as a QR code locally and must not be logged or written to history. After the user scans it in Signal on the primary phone, `finishLink` completes provisioning. `signal-cli` documents these operations and the JSON-RPC message format. [3]

```text
# Start the child process with an argument vector, not a shell string:
signal-cli --data-dir <ODRYSS-private-signal-directory> jsonRpc

# Write to the child's stdin:
{"jsonrpc":"2.0","method":"startLink","id":"link-1"}

# Read the deviceLinkUri from the matching stdout response and render it as a QR.
# After the user scans it, write:
{"jsonrpc":"2.0","method":"finishLink","params":{"deviceLinkUri":"<URI returned by startLink>","deviceName":"ODRYSS"},"id":"link-2"}
```

The exact client must also handle asynchronous receive notifications, process restarts, schema changes, attachment transfer, deleted/revoked devices, migration, and safe shutdown. Keep the Signal data directory out of backups and exports unless the user explicitly requests a protected backup flow. Never include message bodies, link URIs, keys, or attachment paths in logs. Render untrusted message text as text, not HTML.

Do not build the prototype directly on `libsignal` as if it were a stable client SDK. Signal's own README says third-party use is unsupported and the public APIs may change. `signal-cli` also warns that older releases can stop working when Signal's servers change. [2] [7]

## Release gates for a messaging feature

Do not describe Signal or Telegram as integrated until the applicable checks pass on supported Windows and Linux builds.

### Telegram checks

- Sign in, restart ODRYSS, and confirm the Telegram login persists only in the Telegram context.
- Sign out or clear Telegram data and confirm ordinary browser cookies and history are unchanged.
- Open an ODRYSS private window and verify it never sees the persistent Telegram session.
- Try a Telegram login redirect, internal link, external link, popup, and `window.open`; verify all stay in the dedicated context or are deliberately opened externally.
- From the Telegram page, try to call `window.odryss` and internal bridge methods. Confirm no privileged operation succeeds.
- Test notification allow, deny, revoke, restart, hidden panel, minimized browser, and closed browser. Record which states CEF and the operating system actually support.
- Test microphone and camera allow/deny for calls. Confirm the prompt names the requesting origin and each permission can be revoked. Confirm display capture is never silently allowed.
- Test call audio routing, device changes, sleep/wake, DPI changes, and panel resize.
- Test Telegram after filter-list updates, during network loss, and with downloads. Confirm narrowly scoped exceptions and safe download prompts.

### Signal checks for the official-app path

- Verify the menu launches the installed app without a shell, and handles missing app, failed launch, and already-running app cases.
- Link Signal Desktop from the primary mobile app and confirm messages remain in the official client. Check the linked-device list on the phone and unlink it again.
- Verify ODRYSS never receives Signal message text, account identifiers, or key material through logs, crash reports, browsing history, diagnostics, or telemetry.

### Additional Signal checks if `signal-cli` is approved

- Link a secondary device using a QR generated locally. Confirm no registration path can replace the user's primary phone account by accident.
- Send and receive text, group messages, attachments, reactions, edits/deletes, disappearing messages, and multi-device sync. Explicitly document unsupported features, including calls if not implemented.
- Restart ODRYSS and the child during active receiving. Verify recovery does not duplicate messages or corrupt account state.
- Check file ACLs for the Signal data directory, temporary attachments, crash dumps, logs, backup/export paths, and uninstall behavior.
- Inspect network destinations. Confirm the client connects only to Signal services required by Signal, with no third-party relay.
- Test a `signal-cli` upgrade against a test account before users receive it. Pin and monitor versions; do not assume a release remains compatible indefinitely.
- Complete a license and distribution review for `signal-cli`, its dependencies, and the ODRYSS package before bundling it.

## References

[1]: https://support.signal.org/hc/en-us/articles/360007320551-Linked-Devices "Signal linked devices"
[2]: https://github.com/AsamK/signal-cli "signal-cli project and maintenance notes"
[3]: https://github.com/AsamK/signal-cli/blob/master/man/signal-cli-jsonrpc.5.adoc "signal-cli JSON-RPC manual"
[4]: https://telegram.org/faq "Telegram FAQ"
[5]: https://github.com/morethanwords/tweb "Telegram Web K project and license"
[6]: https://github.com/signalapp/Signal-Desktop "Signal Desktop source and license"
[7]: https://github.com/signalapp/libsignal "libsignal project and API support statement"
[8]: https://cef-builds.spotifycdn.com/docs/158.0/classCefRequestContext.html "CEF 158 request contexts"
[9]: https://cef-builds.spotifycdn.com/docs/158.0/classCefPermissionHandler.html "CEF 158 permission handler"
