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
  cef/        client handler (per-browser), request handler, main window,
              window manager, odrss scheme handler, favicon fetcher
  bridge/     CefMessageRouter browser-side handler + JSON API dispatch
  tabs/       Tab model, TabManager (per window), sleeping policy
  privacy/    Adblock filter parser, blocking engine, permissions service
  downloads/  download manager (CEF download handler + SQLite metadata)
  bookmarks/  bookmark tree service
  history/    history service (SQLite)
  settings/   typed settings with defaults + observers
  storage/    SQLite RAII wrapper, versioned schema
  navigation/ omnibox classification, search engine registry
  extensions/ extension scanning + --load-extension wiring
  platform/   paths, process stats, window drag (win/linux)
  util/       JSON, logging, strings, embedded HTTP server, CEF task helpers
ui/           HTML/CSS/TS sources for internal pages
  chrome/     tab strip, omnibox, menus, window controls
  start/      start page (logo, search, top sites, bookmark tiles)
  settings/ history/ bookmarks/ downloads/ extensions/ diagnostics/ error/
  shared/     design tokens (CSS custom properties), bridge.ts
third_party/  cef/ (fetched), sqlite/ (fetched)
assets/       branding icons, filter lists (fetched)
resources/win/ .rc + manifest
tests/unit/   39 unit checks (CEF-free logic)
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
  chrome strip BrowserView (flex 0, 76 DIP target) and one BrowserView per
  tab (flex 1; only the active view is visible).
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

Method families: `window.*`, `tabs.*`, `nav.*`, `bookmarks.*`,
`history.*`, `downloads.*`, `settings.*`, `privacy.*`, `permissions.*`,
`extensions.*`, `search.suggest`, `diagnostics.info`, `page.inspect`.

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
