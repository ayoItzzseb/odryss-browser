# ODRYSS architecture

## Process model

ODRYSS uses CEF's multi-process model with a **single executable**: the first
process is the browser process; CEF relaunches the same binary with
`--type=...` for GPU, network, utility, zygote, and renderer processes.
`main_win.cpp` / `main_linux.cpp` call `CefExecuteProcess` with the shared
`OdryssApp` before anything else, so every process registers the `odrss`
custom scheme and the correct process-type behavior.

The **CEF sandbox is enabled** on Windows (CEF 158 bootstrap model:
`bootstrap.exe` copied to `odryss.exe` creates the sandbox info object and
the `odryss.dll` client forwards it into CEF; `settings.no_sandbox` stays
false). Linux uses the same code without the Windows sandbox helper
(documented limitation).

The browser process runs `CefRunMessageLoop()` on the main thread
(single-threaded mode). Renderers are the standard Chromium render processes.

## Module layout

```
src/
  app/        entry points, AppContext (service container), CefApp
  cef/        client handler (per-browser), request handler, find handler,
              main window, window manager, odrss scheme handler, favicon fetcher
  bridge/     CefMessageRouter browser-side handler + JSON API dispatch
  tabs/       Tab model, TabManager (per window), sleeping policy
  privacy/    Adblock filter parser, blocking engine, permissions service
  downloads/  download manager (CEF download handler + SQLite metadata)
  bookmarks/  bookmark tree service
  history/    history service (SQLite)
  settings/   typed settings with defaults + observers
  storage/    SQLite RAII wrapper, versioned schema
  navigation/ omnibox classification, search engine registry, zoom_utils
  extensions/ extension scanning + --load-extension wiring
  platform/   paths, process stats, window drag, crash_handler (win/linux)
  update/     update config, manifest, release selector, url guard, ed25519,
              pinned update_key (Ed25519 verifier lives here)
  util/       JSON, logging, strings, embedded HTTP server, CEF task helpers
  tools/      odryss_sign (Ed25519 keygen/sign/verify), odryss_update_probe
ui/           HTML/CSS/TS sources for internal pages
  chrome/     tab strip, omnibox, find bar, menus, window controls, toasts
  start/      start page (logo, search, top sites, bookmark tiles)
  settings/ history/ bookmarks/ downloads/ extensions/ diagnostics/ error/
  shared/     design tokens (CSS custom properties), bridge.ts
third_party/  tweetnacl/ (vendored, public domain), cef/ sqlite/ (fetched)
assets/       branding icons, filter lists (fetched), THIRD_PARTY_NOTICES
resources/win/ .rc + manifest
tests/unit/   67 unit checks (CEF-free logic)
```

## Threading

| Thread | Work |
| --- | --- |
| UI (main) | CEF message loop, window/tab management, all services, SQLite |
| IO | request filtering (`OnBeforeResourceLoad`), scheme handler |
| Renderer | page rendering, message-router renderer side |
| std::thread | embedded HTTP server accept loop; filter-list parsing task |

SQLite runs in serialized mode with WAL; the browser process confines all DB
access to the UI thread. The filter parser runs on a posted background task
during startup; parsed rules are swapped in under a mutex.

## The embedded UI server

Internal pages are served from **http://127.0.0.1\<ephemeral port\>** by an
embedded HTTP server (`src/util/http_server.cpp`) that binds loopback only,
picks a random free port, and serves whitelisted page directories
(`chrome`, `start`, `settings`, `history`, `bookmarks`, `downloads`,
`extensions`, `diagnostics`, `error`, `favicons`, `shared`) with
`X-Frame-Options: DENY` and a restrictive CSP.

Why not a custom scheme? CEF's Chrome bootstrap (the only bootstrap since
M128) does **not** render custom-scheme responses as HTML — verified during
development: the same response renders correctly through a loopback HTTP
origin but is displayed as source text through a registered
STANDARD+SECURE custom scheme. `odrss://` registration is kept in the code
for future CEF versions; `AppContext::IsInternalUiUrl` treats both as
internal.

## Window architecture

Each browser window is a frameless Alloy-style `CefWindow`:

- `MainWindow` (CefWindowDelegate): owns the vertical BoxLayout with the
  chrome strip BrowserView (flex 0, 76 DIP, or 110 DIP while the find bar is
  visible) and one BrowserView per tab (flex 1; only the active view is
  visible). The strip height is a member (`chrome_height_`), returned by the
  view's owner-aware delegate from `GetPreferredSize`, and
  `SetFindBarVisible(bool)` updates it + calls `InvalidateLayout()`/`Layout()`.
- The chrome strip page (`/chrome/index.html`) renders the tab strip,
  omnibox, navigation buttons, bookmark bar, menus, and window controls in
  HTML/CSS. Frameless dragging is armed by a `mousedown` handler on `#dragbar`
  and `#strip-spacer` and starts once the pointer has moved, calling
  `window.beginDrag`, which reaches `BeginNativeWindowDrag`
  (platform/window_drag): it restores a maximized window, then posts
  `WM_SYSCOMMAND`/`SC_MOVE` so user32 runs its normal modal move loop. Three
  details matter. The CSS must *not* use `-webkit-app-region: drag`: CEF would
  then consume the press with its own move loop, which cannot restore a
  maximized window, so a maximized window could not be un-maximized by
  dragging. The command must be *posted*, not sent, because user32's move loop
  cannot run while nested inside the bridge's IPC callback. And the move must
  not start on mousedown, because the loop runs until the button is released
  and would swallow the second click of a double-click; waiting for movement
  keeps double-click-to-maximize (also detected from `mousedown`, since the
  synthesized `dblclick` event is unreliable here) and normal clicks working.
- `WindowManager` owns all MainWindow instances, creates the incognito
  `CefRequestContext` (empty cache path), and quits the message loop when the
  last window closes.

Known environment issue: under Xvfb (no window manager) CEF 158 composites
browser-view web surfaces to the window root, so the chrome strip height and
content bounds can deviate from the layout model; on desktop Windows/X11
sessions with a WM the layout behaves as designed. See LIMITATIONS.md.

## UI bridge (native <-> page)

- Renderer side: `CefMessageRouterRendererSide` binds `odryssQuery` in every
  frame.
- Browser side: each browser has a `BridgeHandler` that validates origin
  **before** dispatch:
  - chrome UI browser: any frame whose URL is internal;
  - content browser: only the MAIN frame and only when the frame URL is an
    internal page. Web pages therefore cannot reach the bridge, and internal
    pages cannot be embedded by remote documents (X-Frame-Options DENY).
- Request envelope: `{id, method, params}`; reply via
  `Callback::Success(json)` / `Failure(code, message)`. All replies are JSON
  strings; the UI parses them (`bridge.ts`).
- Events (tab updates, blocked counter, download progress, permission
  prompts) are pushed by executing
  `window.odryss._onEvent({event, data})` in every chrome UI browser.

Method families: `window.*`, `tabs.*`, `nav.*`, `find.*`, `zoom.*`,
`bookmarks.*`, `history.*`, `downloads.*`, `settings.*`, `privacy.*`,
`permissions.*`, `extensions.*`, `search.suggest`, `diagnostics.info`,
`page.inspect`, `session.takeCrashNotice`, and the updater's `updater.*`.

## Find in page

`Ctrl+F` pressed in a web page is seen by the content browser's
`ClientHandler::OnPreKeyEvent`, which calls `MainWindow::OpenFindBar()` for
the window that owns that browser. That grows the chrome strip
(`SetFindBarVisible(true)`) and runs `window.odryss.focusFind()` in the chrome
UI, which dispatches the `odryss-find-open` DOM event the chrome page listens
for. The chrome page is the single source of truth for whether the bar is
open: it shows `#findbar`, focuses/selects the input, and calls
`find.open/query/close` on the bridge. `find.open` marks the active tab as the find target and grows
the strip; `find.query` calls `CefBrowserHost::Find(text, forward, matchCase,
findNext)` on the active tab (`CefFindHandler::OnFindResult` in the content
handler turns CEF's callback into a `find.result` event with `count`,
`ordinal`, `finalUpdate`, `tabId` for the chrome page, which renders
`current/total` in `#find-count`). `find.stop` cancels the session,
`find.close` (or a tab switch, which stops the search and emits `find.closed`)
restores the strip to 76 DIP.
The find bar exists only in the chrome UI; web content never reaches these
methods (origin + main-frame gate as for all bridge calls).

## Per-site zoom

`src/navigation/zoom_utils.*` holds the pure logic: Chromium's 17 zoom
presets (25 %…500 %), clamping to 25–500 %, the host→setting key mapping
`zoom.<lowercase host>`, and percent ↔ CEF zoom-level conversion
(`level = ln(percent/100) / ln(1.2)`). The per-host value is stored in the
`settings` table and read by `MainWindow::ApplySiteZoom(host)`, which sets the
zoom level on the active tab's `CefBrowserHost` and emits a `zoom.changed`
event for the toast. Zoom is applied on the active tab's `OnLoadEnd`, on
`OnAddressChange` (same-document navigation keeps the host's zoom) and when a
tab becomes active. `Ctrl+Plus` / `Ctrl+Minus` in page content step through
the presets via `ZoomActiveTab(±1)`; `Ctrl+0` stores an empty value and
resets to 100 %. Internal `odryss://` pages (checked with
`AppContext::IsInternalUiUrl`, never the broader `IsInternalUrl`, which treats
every loopback URL as internal) and the chrome strip are never zoomed.

## Crash handling and session restore

`src/platform/crash_handler_win.cpp` (SEH unhandled-exception filter,
`SetUnhandledExceptionFilter`; `std::set_terminate`; `SIGABRT` handler) writes
a minidump with `MiniDumpWriteDump` (`dbghelp.dll`) to
`<logs_dir>\crash-<stamp>.dmp` and a key=value record to
`<logs_dir>\crash-pending.txt` (time, kind, exception code, faulting
module+offset, dump path), appends a line to `odryss.log`, then lets the
process die. `InstallCrashHandler(GetLogsDir())` is called once in the browser
process at startup: it checks for the previous run's `<logs_dir>\session.running`
marker, records `previousRunCrashed`, and writes a fresh marker.
`MarkCleanShutdown()` removes the marker after `CefRunMessageLoop()` returns.
On startup `OdryssApp` asks `PreviousRunCrashed()`: if true, the session is
restored even when the "restore session" setting is off, a log line is
written, and the chrome UI receives a one-time notice through
`session.takeCrashNotice`; the diagnostics page shows `lastCrash` /
`previousRunCrashed`. The Linux handler records the crash kind and timestamp
in `crash-pending.txt` (no minidump writer) and maintains the same marker.

Session persistence itself: `TabManager::PersistSession()` rewrites the
`session_tabs` table on tab events. During window teardown those events used
to fire after the final save and replace the saved list with an empty one —
`MainWindow::OnWindowClosing` saves the final state first and then calls
`TabManager::BeginWindowClose()`, which sets `suppress_persist_` so teardown
events no longer overwrite the session. On restore the chrome page repaints
the omnibox once with `updateOmnibox(true)` so the restored tab's URL is
shown even if the omnibox already had focus.

Test hook: `ODRYSS_TEST_CRASH=<access-violation|terminate|abort>` arms a
5-second timer after startup that deliberately crashes the browser through
the installed handler (used by `scripts/test-crash.ps1`; inert unless the
variable is set).

## Data storage

SQLite database `<user_dir>/odryss.db` (WAL). Schema versioned with
`PRAGMA user_version` (v1). Tables: `settings`, `bookmarks`, `history`,
`favicons`, `downloads`, `session_tabs`, `permissions`, `extensions`,
`filter_state`. Profile directories (Windows: `%LOCALAPPDATA%\ODRYSS`,
Linux: `~/.local/share/odryss`): `profile/` (CEF cache), `logs/`,
`extensions/`, `favicons/`.

## Tab sleeping

A self-rescheduling UI task runs every 30 s and asks each TabManager to
evaluate the policy. A tab sleeps when: not active, not pinned, no audio
stream open (CefAudioHandler lifecycle), not excluded, and idle longer than
the configured timeout. Sleeping closes the browser object and keeps URL +
title; waking recreates it. Session rows are refreshed on every tab event.
See LIMITATIONS.md for what a sleeping tab loses (scroll position, forward
stack).

## Performance instrumentation

Startup timings (`process_start -> cef_init_end -> first_window ->
chrome_ui_loaded`) are logged and shown on the diagnostics page together with
live per-process RSS (`Toolhelp32` + psapi on Windows, `/proc` on Linux),
filter statistics, and blocked counters. `scripts/benchmark.ps1` automates
the full procedure documented in PERFORMANCE.md.
