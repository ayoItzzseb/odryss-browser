# ODRYSS release notes

## v0.9.15 — privacy, lifecycle, and updater hardening

### Browser reliability and privacy

* Private windows no longer write browsing history, favicon records, or global
  download metadata. The downloads themselves remain available for the current
  session.
* Closing the CEF browser for a sleeping tab now preserves the tab entry and
  its session state. A deliberate tab close during sleep still removes it.
* Startup now restores every persisted non-private window, rather than only
  the first window slot.
* Core Windows file/directory helpers and startup logging now convert UTF-8
  paths to wide Win32 APIs, covering non-ASCII installation and profile paths.
  The UI server also contains request-handler exceptions so a malformed
  request cannot terminate its accept thread.
* Permission prompt IDs are generated process-wide, preventing simultaneous
  prompts in different windows from colliding.
* Managed extensions are scanned at startup before Chromium receives its
  extension load list.

### Security and integrations

* The embedded UI server now rejects malformed URL escapes, encoded backslashes,
  traversal components, and paths that resolve outside their page directory.
* Linux download-folder opening launches `xdg-open` directly instead of
  interpolating a user-controlled path into a shell command.
* Signal RPC requests are failed promptly when `signal-cli` exits or the
  integration stops. A configured executable is reported available only when
  the path is a valid executable.

### Release and updater integrity

* Stable and beta build versions are passed consistently into the binary,
  package, and installer. Inno Setup receives a separate numeric Windows file
  version, so prerelease labels do not break installer compilation.
* The installer now selects the desktop shortcut by default. Packaging fails
  when required CEF or chrome UI startup files are absent. Release CI launches
  the untouched Setup.exe payload from a non-ASCII install path. The updater
  now marks a build healthy only after the internal chrome UI main frame
  returns HTTP 200; otherwise, the installer helper rolls back. Startup logs
  also record window-close and chrome-load failures for troubleshooting.
* Release CI verifies that the signing secret matches the public key pinned in
  the client before signing release assets. The updater E2E suite now checks
  that wrong hashes and filenames in `checksums.txt` are rejected. The release
  checksum file also keeps a legacy staging-name entry so already-published
  v0.9.13/v0.9.14 clients can update to this version.
* Windows CI runs the headless UI regression suite in addition to native tests.

## v0.9.14 — Windows installer and updater verification

### Windows installer

* Added a per-user Inno Setup installer, `ODRYSS-Setup-0.9.14.exe`. It installs
  to `%LOCALAPPDATA%\Programs\ODRYSS` and adds a Start Menu shortcut, with an
  optional desktop shortcut. The portable ZIP remains the built-in updater's
  package.

### Auto-updater verification

* Release CI installs the generated Setup.exe in an isolated per-user
  directory, then tests signed update download, tamper rejection, package
  replacement, browser relaunch, and the post-update health check.

## v0.9.13 — Telegram and Signal messaging

### Telegram

* Added Telegram Web in a browser side panel backed by a dedicated persistent
  CEF request context. The panel has no access to the ODRYSS browser bridge.
* Restricted navigation to approved HTTPS Telegram service hosts. User-initiated
  external links open in ordinary tabs; external redirects are blocked.
* Added a Settings control and menu toggle, default-deny handling for
  notifications, camera and microphone, and one-off Save As handling for
  downloads.

### Signal

* Added an internal Signal page with QR-based companion-device linking, account,
  contact and group selection, text sending, and in-memory incoming text display.
* The browser starts the separately installed, unofficial `signal-cli` through
  local JSON-RPC over standard input/output. ODRYSS does not launch Signal
  Desktop or expose a local HTTP listener for this integration.
* This implementation handles text messages only. Calls, attachment transfer,
  reactions, edits/deletes and disappearing-message controls are not included.

## v0.9.12 — integration guidance and release documentation

* Added a repository-specific comparison and implementation plan for possible
  Telegram and Signal integrations, including starter code and test gates.
  Neither messaging client is implemented or included in this release.
* Corrected security and build documentation to reflect the signed updater,
  the current 67-test native suite, and the public repository's disclosure
  policy. Aligned the CMake and Windows resource versions with this tag.

## v0.9.11 — signed updates, find bar, per-site zoom, crash recovery

This release adds the three missing browsing features and closes the biggest
gap in the update system: update manifests are now signed with Ed25519.

### Signed update manifests

* **The manifest is authenticated, not just hashed.** Every release now ships
  a fourth asset, `update-manifest.json.sig`: a detached Ed25519 signature
  over the exact bytes of `update-manifest.json`. The client verifies it
  against a public key compiled into the browser (`src/update/update_key.cpp`)
  **before** the manifest is parsed. A tampered manifest, a signature made by
  a different key, a missing `.sig` asset or a failed download of it all
  reject the release; the release selector ignores any release that does not
  list all four assets. This means someone who can publish to the repository
  (a compromised GitHub account, a stolen token) still cannot push an update
  that installed browsers will accept without the private key.
* **Crypto:** public-domain TweetNaCl vendored in `third_party/tweetnacl/`
  behind `src/update/ed25519.*` — no OpenSSL/BCrypt key API dependency, no new
  runtime DLL. Keys are standard Ed25519 (RFC 8032) and the pinned key was
  generated with OpenSSL and cross-checked. Provenance, file hashes and the
  two local edits are in `third_party/tweetnacl/README.md`; attribution is in
  `assets/licenses/THIRD_PARTY_NOTICES.txt`.
* **Tooling:** `odryss_sign` (`build/tools/Release/odryss_sign.exe`) does
  `keygen`, `sign` and `verify`. `scripts/make_update_manifest.ps1` requires a
  signing key and never writes an unsigned manifest. `.github/workflows/release.yml`
  reads the key from the `ODRYSS_SIGNING_KEY` repository secret, signs, deletes
  the temporary key file and uploads the `.sig` asset with the release.
* **Offline end-to-end test:** `scripts/test-updater.ps1` (22 checks) builds a
  throwaway key, a real signed manifest and a real package, serves them from a
  loopback server in GitHub API shape, and drives the real update pipeline
  (`odryss_update_probe`): signed release accepted → tampered manifest rejected
  → release without `.sig` ignored → unreachable `.sig` fails closed → wrong
  key rejected → up to date reported → real `apply_update.ps1` swap →
  relaunched browser writes the health marker. Test-only environment switches
  (`ODRYSS_UPDATE_TEST`, `ODRYSS_UPDATE_API_BASE`, `ODRYSS_UPDATE_PUBKEY`) are
  documented in `docs/AUTO_UPDATER.md`; see `docs/UPDATE_SECURITY.md` for the
  threat model, key custody and rotation.
* **New unit tests (6 + 3 zoom, 67 total):** the release selector requires
  the `.sig` asset; Ed25519 against the RFC 8032 test vector; sign/verify plus
  tamper rejection; signature-asset and key-file parsing; the pinned key is a
  valid 32-byte key; the test-mode loopback exception is honored only when
  `ODRYSS_UPDATE_TEST` is set and never for remote hosts.

### Find in page

* `Ctrl+F` on a web page opens a find bar in the chrome strip (the strip grows
  from 76 to 110 DIP while it is visible and the page view shrinks to match).
  The search string is highlighted in-page; the bar shows `current/total`,
  `Enter` / `Shift+Enter` (or the arrows) step through matches, `Esc` or the
  close button dismisses it. The bar closes on tab switch and the search stops
  when closed. New bridge methods: `find.open`, `find.close`, `find.query`,
  `find.stop`; `CefFindHandler::OnFindResult` feeds the count.
* The `Ctrl+F` arrives in the page process, so the content view calls
  `OpenFindBar()` on its owning window, which asks the chrome page to focus
  the bar via `window.odryss.focusFind()` → the `odryss-find-open` DOM event.
  The chrome page owns bar visibility (so it can never get out of sync with
  the native layout).

### Per-site zoom

* `Ctrl+Plus`, `Ctrl+Minus` and `Ctrl+0` zoom the active tab through Chromium's
  standard presets (25 % → 500 %), show a short toast with the new percentage,
  and persist the level **per host** in settings as `zoom.<lowercase host>`.
  The zoom is reapplied when a page in that host finishes loading, on
  same-document address changes and when the tab becomes active. `Ctrl+0`
  clears the stored entry. Internal `odryss://` pages and the chrome strip are
  never zoomed.
* New helpers: `src/navigation/zoom_utils.*` (presets, clamping, percent ↔
  CEF level conversion, settings key) with unit tests; bridge methods
  `zoom.change` / `zoom.get` and the `zoom.changed` event.

### Crash handler and restore after a crash

* An unhandled exception, `std::terminate` or `abort` in the browser process
  now writes a minidump (`logs\crash-<stamp>.dmp` via `MiniDumpWriteDump`) and
  a readable `logs\crash-pending.txt` (time, kind, exception code, faulting
  module+offset, dump path), appends a line to `odryss.log` and leaves the
  `logs\session.running` marker behind. The diagnostics page shows the last
  crash record.
* On the next start, a leftover `session.running` marker means the previous
  run ended uncleanly: the saved session is restored **even if
  "restore session" is turned off**, and the chrome UI shows a one-time "ODRYSS
  didn't shut down properly — your tabs were restored" notice
  (`session.takeCrashNotice`). A clean exit removes the marker.
* Linux records `crash-pending.txt` and the marker (no minidump writer yet).
* **Clean-exit session restore was broken and is fixed:** closing the last
  window ran `TabManager` persistence while the window was being destroyed,
  overwriting `session_tabs` with an empty list, so a normal restart restored
  nothing. `MainWindow::OnWindowClosing` now persists the final state and then
  calls `TabManager::BeginWindowClose()` to suppress further writes during
  teardown. A restored tab also now shows its URL in the omnibox (previously
  the first repaint skipped it) and gets its stored zoom applied.
* **Test:** `scripts/test-crash.ps1` (21 checks) starts the real browser with
  `ODRYSS_TEST_CRASH=<access-violation|terminate|abort>` (armed 5 s after
  startup), then verifies the crash artifacts, the marker, forced restore with
  `session.restore=0`, the one-time notice and the clean-shutdown exit code 0.

### Verification for this release

* `odryss_tests.exe`: **67 passed, 0 failed** (58 before; +9 new cases: six
  for the signed-update pipeline and three for zoom).
* `scripts/test-updater.ps1`: **22 checks passed**.
* `scripts/test-crash.ps1`: **21 checks passed** (access-violation run).
* Runtime GUI check on the Windows build with real key input: `Ctrl+F` opens
  and focuses the bar, highlights matches, count `1/4`, `Enter` advances,
  `Esc` closes; `Ctrl+Plus` twice shows 125 %, persists `zoom.127.0.0.1=125`,
  survives relaunch, `Ctrl+0` resets to 100 % and clears the row; after a
  normal close and relaunch the tab, its URL in the omnibox and its zoom come
  back.

## v0.9.10 — the window can be dragged again

**The frameless window could not be moved at all.** Root cause was a three-part
mismatch, not one bug:

* The chrome page marked its title strip and tab-strip spacer with
  `-webkit-app-region: drag`, but the app never implemented
  `CefDragHandler::OnDraggableRegionsChanged`, so CEF had nothing to do with
  those regions — and because they were declared, the press was withheld from
  the page's own `mousedown` handler. Neither path ran.
* `BeginNativeWindowDrag` used `WM_SYSCOMMAND`/`SC_MOVE` *synchronously*
  (`SendMessage`) from inside the bridge's IPC callback. user32's modal move
  loop cannot run nested there, so the window never moved.
* Nothing restored a maximized window, which a frameless window does not get
  for free.

**Fix.** Dragging is now one path: `mousedown` on `#dragbar` / `#strip-spacer`
arms a drag, which starts once the pointer actually moves → `window.beginDrag`
→ `BeginNativeWindowDrag`, which restores a maximized window, recentres it
under the cursor and *posts* `WM_SYSCOMMAND`/`SC_MOVE` so user32 runs its own
move loop. The `-webkit-app-region: drag` declarations are gone, deliberately
(CEF's native regions start a move but cannot un-maximize first). Waiting for
movement matters twice over: the move loop runs until the button is released,
so starting it on mousedown would swallow the second click of a double-click,
and plain clicks on the strip must not move anything. Double-click-to-maximize
still works (detected from the same `mousedown` events, because the synthesized
`dblclick` is unreliable for this path).

Verified by driving real input at the build: a normal drag moves the window by
the delta, dragging a maximized window restores and moves it, and
double-clicking the strip toggles maximize.

Also in this release: `window.*` bridge calls act on the window that owns the
calling chrome page instead of whichever window is newest.

## v0.9.9 — menu, sound and typing fixes, plus the audit repair pass

* **Main menu** (top-right button) now opens in a native overlay above the page instead of being cut off inside the 76px toolbar.
* **Sound works again.** The audio handler was capturing every page's audio and discarding it; audio now plays through the normal output. Trade-off: the per-tab audio indicator and audio-based sleep protection no longer update (see docs/LIMITATIONS.md).
* **Typing works again on websites.** The key handler swallowed every key press on page content; now only real shortcuts (Ctrl+T/W/R/D/H/J/L/I, Ctrl+Shift+T/I/Delete, F5) are consumed, and AltGr combinations are never shortcuts.
* Start page, bookmarks, history, downloads, extensions, settings, tab strip and suggestions show website-controlled text as text only.
* Bookmark export writes valid JSON; history clearing resets the search box; suggestion clicks work (bridge loaded); error and extensions pages are styled; tracker count moved to a privacy shield button; correct active tab at startup; native context menu at the cursor; `tabs.create` only accepts allow-listed URL schemes.
* Full details: docs/AUDIT_REPAIR_REPORT.md.

## v0.9.8 — the three runtime UI bugs (settings raw HTML, autocomplete, update pill)

All three reported bugs traced to two shared root causes plus one UI
lifecycle defect, fixed at the source rather than papered over.

**1. `odrss://settings` displayed raw HTML.** Root cause: navigation paths
passed the canonical `odrss://` URL straight to `LoadURL`/`CreateTab`, but
CEF's Chrome bootstrap does not render custom-scheme responses as HTML
(documented in ARCHITECTURE.md; verified during development) — the bytes
arrive but render as `text/plain`. Only `tabs.create` with an *empty* URL
and the startup page used the embedded loopback server; the omnibox and
every menu item went through the broken scheme path. Fix: a pair of pure,
unit-tested mapping helpers (`OdryssUrlToLoopbackUrl` /
`LoopbackUrlToOdryssUrl` in `url_utils`) plus `AppContext::ResolveLoadUrl`
(writes the URL CEF loads: loopback) and `AppContext::CanonicalTabUrl`
(folds loopback URLs back to `odrss://` on tab URL change so the omnibox,
session store, and history never expose the ephemeral port). Applied at the
two load choke points — `MainWindow::CreateTabView` (covers create/wake/
duplicate/reopen/restore) and `nav.omnibox` — so every entry point
(omnibox, menus, update pill, links) lands on the rendering path.

**2. Suggestion dropdown persisted over pages and swallowed half the
window.** Two independent defects:
  - *Layout latch:* the chrome strip's `ChromeViewDelegate` returned
    `CefSize(0, 76)`. CEF treats an empty `CefSize` (either dimension == 0;
    see `gfx::Size::IsEmpty` and the `CefBrowserViewView` fallback in
    `browser_view_view.cc`) as "no preference" and falls back to the web
    contents' preferred size, so the strip latched onto the page's grown
    height and the in-page 240px dropdown rendered fully inside it — the
    huge dead area in the screenshots. The delegate now returns a non-zero
    width and the strip is pinned at 76 DIP.
  - *Lifecycle:* with the strip pinned, an in-page dropdown can no longer
    display (a BrowserView cannot paint past its bounds), so suggestions
    moved to a dedicated overlay BrowserView (`ui/suggest/`, created via
    `CefWindow::AddOverlayView(CEF_DOCKING_MODE_CUSTOM, can_activate=false)`,
    positioned from the omnibox rect). It floats above the page without
    resizing the viewport, matches the omnibox width, caps at 208px with
    internal scrolling, and closes on Enter, Escape, blur, navigation,
    tab switch, window drag, and resize. The stale-response race that used
    to reopen the dropdown after navigation is gone (`suggestSeq` guard).
    Keyboard navigation (ArrowUp/Down + Enter) is preserved; the overlay
    never takes OS focus so the omnibox keeps the edit session.

**3. Update pill opened the broken settings page.** The pill click navigated
to `odrss://settings` — bug 1 made that look like "the button opens garbage".
Now fixed by (1); in addition the click also fires `updater.checkNow`
(idempotent — `UpdateService::StartWorker` already refuses concurrent
workers via an atomic CAS), so the settings page lands directly in a live
check. The pill itself still renders only for genuine `available`/`staged`
states; no fake checks, checksum/manifest verification untouched.

**New files:** `ui/suggest/index.html`, `ui/suggest/suggest.css`,
`ui/suggest/suggest.ts` (whitelisted in the HTTP server and the retained
odrss scheme handler). **Bridge methods added:** `chrome.showSuggest`,
`chrome.hideSuggest`, `chrome.suggestSel`, `chrome.suggestPick`,
`chrome.suggestReady` (all gated by the existing internal-frame security
gate in `bridge_router.cpp`; websites still cannot reach the bridge).

**Verification honesty:** the Linux dev sandbox has no MSVC/Windows SDK, so
the Windows DLL link and `START-HERE.bat` still run only on your machine
(the v0.9.7 CRT fix must stay in place). What *was* run here against CEF
158.0.7 linux64: the full CMake build of every shared source including
`main_window.cpp` (the overlay code), the unit suite including new
round-trip tests for the URL mapping, and the TypeScript build including
`suggest.ts`. The overlay popup behavior itself needs a visual check on
Windows: type in the omnibox, confirm the dropdown floats over the page at
the right width, press Escape, switch tabs, navigate — the popup must close
in each case.

## v0.9.7 — the last two stage-4/5 compile errors (RAWRITZME, 2026-12-10)

The v0.9.6 bootstrap run on RAWRITZME got past configure (CMake 4.5.1,
generator "Visual Studio 18 2026", SDK 10.0.22621 picked from the registry,
ATL warning is cosmetic and ignorable) and compiled the whole tree -
libcef_dll_wrapper, odryss_sqlite, every ODRYSS source, and even
`odryss_tests.exe` linked. Exactly one translation unit failed:
`src\platform\process_stats_win.cpp`, with three compiler errors from two
root causes.

**Two root causes, both fixed:**

1. **`std::sort` without `<algorithm>` (C2039 'sort': is not a member of
   'std' + C3861 identifier not found, line 73).** Same failure class as
   the v0.9.6 `<mutex>` fix: recent MSVC STL versions no longer provide
   `<algorithm>` transitively through `<vector>` (the file relied on
   `process_stats.h` including `<vector>`). `process_stats_win.cpp` now
   includes `<algorithm>`, `<string>` and `<vector>` directly, and
   `tab_manager.cpp` - which uses `std::find_if` and only compiled by
   transitive luck - got the same explicit `<algorithm>` include as
   insurance against the next STL pruning.
2. **Wide `WCHAR[260]` passed to narrow `AsciiLower` (C2664, line 40).**
   CEF's target properties define `UNICODE`/`_UNICODE`, so
   `PROCESSENTRY32::szExeFile` is a `WCHAR[260]` buffer, but `AsciiLower`
   takes `const std::string&` - no conversion exists, so MSVC refused the
   call ("Types pointed to are unrelated"). A `WideToUtf8` helper (the
   exact two-call `WideCharToMultiByte(CP_UTF8, ...)` idiom already used in
   `paths_win.cpp` and `update_platform_win.cpp`) now converts the exe name
   before `AsciiLower`, so process names with non-ASCII characters are
   handled correctly too.

**Also in this release:** the dead command-line classification code in
`process_stats_win.cpp` (an unused `ClassifyCommandLine` helper and unused
`cmdline`/`cmdline_str`/`env_block` locals left over from an abandoned PEB
approach) was removed; behavior is unchanged - classification stays
PID-order based, now documented at the sort site.

**Verification honesty:** the Linux dev sandbox has no MSVC/Windows SDK and
cannot run START-HERE.bat, so the fixes are verified by log-driven error
mapping against the user's transcript, a cross-check that no other file in
`src/` or `tests/` uses a std:: facility without its standard include (an
84-pattern audit; the additional real findings - `tab_manager.cpp` and
`http_server.cpp`, plus `download_manager.cpp` missing `<functional>` - got
the same one-line insurance include; the only remaining audit hits are
`std::atomic` usages guaranteed by `update_platform.h`) and a check that no
other wide Win32 buffer is passed to a narrow string helper
(Toolhelp/psapi usage exists only in `process_stats_win.cpp`). The final
proof is the next `START-HERE.bat` run on Windows.

**Packaging regression fixed (found on RAWRITZME, 2026-12-10 01:21):**
the first v0.9.7 zip shipped with 5 files missing -
`src\extensions\extension_manager.cpp/.h` and
`ui\extensions\extensions.js/.ts/index.html` - which the bootstrap's
incomplete-tree guard correctly refused to build (CMakeLists.txt:57 lists
extension_manager.cpp and bridge_api/odr_app/app_context include its
header, so configure would have failed anyway). The files are restored
byte-for-byte from the v0.9.6 zip (the copy that compiled clean on this
machine; the work tree had silently lost them between releases - a full
recursive file-list diff v0.9.6 zip vs v0.9.7 zip is now part of release
verification and is empty). The guard itself was upgraded while
diagnosing: it now prints exactly WHICH files are missing (instead of
listing all possibilities), auto-detects the classic nested-extraction
mistake ("Extract All" creates a folder named after the zip inside the
current folder) and continues the setup from the found complete copy
automatically, and the no-nested-copy case now suggests re-downloading
the zip because interrupted downloads extract partially. Guard behavior
verified with three control-flow scenarios (complete / nested / broken)
under a real PowerShell parser; syntax AST-checked for PS 5.1.

## v0.9.6 — first successful compile-fix release (RAWRITZME, 2026-12-10)

v0.9.5 finally got bootstrap stages 1-3 green on RAWRITZME (VS 2026 18.13,
MSVC 14.52.37025, CMake 4.5.1, SDK 10.0.22621): CEF 172.8 MB fetched via
.NET streaming with integrity + staging validation, SQLite/filter lists/UI
all fine. Stage 4 (compile) then failed with MSVC C2xxx errors. The user's
transcript plus build.log allowed every error to be mapped to source fixes
(v0.9.5 shipped source defects that older toolchains never surfaced; this is
the first machine that got far enough to compile the tree).

**Six root causes, all fixed:**

1. **`WindowManager::CreateWindow` collided with the winuser.h macro.**
   With UNICODE defined, windows.h declares `CreateWindow` -> `CreateWindowW`
   as a function-like macro, so every declaration/call of a method named
   `CreateWindow` was preprocessor-mangled (warning C4003 -> error C2220
   under /WX, then bogus C2059/C2761 errors in window_manager.cpp,
   odr_app.cpp, bridge_api.cpp, plus cascades into app_context.cpp and
   main_window.cpp). Renamed to `CreateMainWindow` (header, definition and
   both call sites) with an explanatory comment in the header.
2. **`client_handler.h` used `std::mutex` without including `<mutex>`.**
   Recent MSVC STL versions stopped transitively providing `<mutex>` through
   `<map>` (C2039 'mutex': is not a member of 'std'). The header now includes
   `<map>`/`<mutex>`/`<vector>` it uses directly; sibling files that use
   `std::mutex`/`std::thread` (app_context.cpp, privacy_engine.cpp,
   database.cpp, update_service.cpp) got the same explicit includes as
   insurance against the next STL pruning.
3. **`process_stats_win.cpp` included `<psapi.h>`/`<tlhelp32.h>` without
   `<windows.h>` first.** Both headers require the windows.h types
   (BOOL/DWORD/WINAPI); the missing types exploded into ~100 errors inside
   the SDK's psapi.h. `<windows.h>` is now included first.
4. **`strings.cpp` used `INVALID_FILE_NAME`**, which fileapi.h only defines
   for WINVER >= 0x0602; the CEF toolchain targets an older WINVER
   (C2065: undeclared identifier). Replaced with the documented failure
   sentinel of GetFileAttributes, `INVALID_FILE_ATTRIBUTES` (defined
   unconditionally, same value, correct semantics).
5. **`update_platform_win.cpp` used `NT_SUCCESS`**, which lives in
   ntstatus.h - deliberately not included by windows.h/bcrypt.h
   (C3861: identifier not found). A guarded fallback macro with the exact
   ntstatus.h definition is now provided.
6. **`http_server.cpp` used POSIX `ssize_t` and a mismatched
   `HandleConnection` signature.** MSVC has no `ssize_t` (C2065 x2); the
   header declares `HandleConnection(int)` while the definition used
   `SocketFd` (SOCKET = 64-bit) which failed to bind and cascaded into
   C2511/C2597. Fixed with an `_MSC_VER`-scoped `using ssize_t = SSIZE_T;`,
   an `int` definition matching the header, and an explicit
   `static_cast<int>` at the accept-loop call site to stay warning-clean
   under /WX.

**Bootstrap/build script repairs in the same release:**

- `Repair-OdryssKitsRoot` no longer reports State="failed" when both
  registry views were **already correct** - that false positive made every
  v0.9.5 run print the scary "run BOTH reg add commands in an ADMINISTRATOR
  prompt" advisory even though nothing was wrong. "fixed"/"needs admin"
  cases behave exactly as before.
- `Get-OdryssCmakeDiagnosis` recognizes compile/link error signatures
  (returns "compile" instead of "unknown"), and the failure banner now
  prints the FIRST `error Cxxxx` / `error LNKxxxx` lines from the full
  build log directly to the console, so the next failure (if any) can be
  reported without digging through `build\cmake-build.log`.
- Version stamps aligned: CMake `ODRYSS_VERSION`, the .rc
  FILEVERSION/PRODUCTVERSION and this file now all say 0.9.6 (v0.9.5 still
  stamped 0.9.4 in these places).

**Verification honesty:** the Linux dev sandbox has no MSVC/Windows SDK and
cannot run START-HERE.bat, so these fixes are verified by log-driven error
mapping, a mocked-winuser.h macro-collision compile (old declaration fails,
renamed one compiles), PowerShell AST parse checks of every edited script
and grep assertions that no old pattern remains - the final proof is the
next `START-HERE.bat` run on Windows.

## v0.9.5 — SDK discovery repair for Visual Studio 2026 (RAWRITZME, 2026-12-10)

After the user's full reinstall, the v0.9.4 bootstrap still failed at stage
1/5: `[FAIL] No usable Windows 10/11 SDK found (checked vswhere, registry and
the Windows Kits filesystem)` — while VS 2026 (18.10.2), MSVC 14.51.36231,
CMake 4.5.1 and the generator were all detected fine.

**Root cause analysis.** The v0.9.4 SDK probe searched exactly one filesystem
root (`C:\Program Files (x86)\Windows Kits\10`), one registry location per
view, and validated the vswhere-reported SDK version only against that same
x86 root. On Visual Studio 2026 machines this is wrong in two documented
ways:

1. **Known VS 2026 install bug (Microsoft Developer Community #11052034):**
   the installer can write the `Windows Kits\Installed Roots\KitsRoot10`
   registry value to the wrong Windows Kits folder (`C:\Program
   Files\Windows Kits\10\` instead of `C:\Program Files (x86)\Windows
   Kits\10\`, or the SDK may live in either folder depending on install
   channel). MSBuild then computes zero include/lib paths and every compile
   dies with `C1083: Cannot open include file ('ctype.h'/'stdio.h')` even
   though the SDK files are on disk. A checker that trusts only one root or
   only the registry reproduces the same blindness.
2. **The SDK can genuinely be absent** after a fresh VS reinstall with a
   minimal component set — in which case the failure message must carry
   enough detail to fix it in one pass instead of another blind round trip.

### Fixed

- **bootstrap-common.psm1 — `Get-OdryssWindowsSdkInfo` rewritten (v0.9.5):**
  - scans BOTH `C:\Program Files (x86)\Windows Kits\10` (classic) AND
    `C:\Program Files\Windows Kits\10` (new VS 2026 layout) — every source
    (vswhere, registry, filesystem) validates candidates against both;
  - registry probe now covers `Windows Kits\Installed Roots` in the 64-bit
    view AND `WOW6432Node`, plus the legacy `Microsoft SDKs\Windows\v10.0`
    keys in both views (4 keys, was 2);
  - new `ODRYSS_WINDOWS_KITS_DIR` override, checked first, for SDKs on other
    drives / custom folders;
  - version folders are sorted numerically (was lexicographic) and both
    3-part and 4-part version forms are accepted;
  - **every probe step is recorded** — `Show-OdryssSdkProbeReport` prints
    the full trace (which roots exist, which versions were found, exactly
    why each was rejected) to console AND `build\bootstrap.log` on every
    SDK failure path. A log sent back is now always decisive.
- **New KitsRoot10 repair (`Repair-OdryssKitsRoot` /
  `Invoke-OdryssKitsRootRepair`):** whenever a validated SDK tree is found
  and the registry points elsewhere, bootstrap/build correct `KitsRoot10`
  (both registry views) to the validated root — Microsoft's own suggested
  workaround for the VS 2026 bug. Without admin rights the exact elevated
  `reg add` commands are printed instead. Never writes a path that has not
  been validated to contain a complete SDK.
- **bootstrap.ps1 / build.ps1 / check_env.ps1:** SDK ok-line now shows the
  root path; failure path prints the probe trace; KitsRoot10 repair runs on
  every successful SDK detection.
- **CMake failure diagnosis:** `C1083: Cannot open include file` for ANY
  header (e.g. the `ctype.h` signature of the KitsRoot10 bug) now maps to
  the SDK diagnosis, which also runs the probe trace + repair attempt.

### Verified

- PowerShell parser: all four edited scripts parse clean (pwsh 7.4.6).
- Functional suite `scripts/test_sdk_v095.ps1` (runs the real module under
  pwsh): 22/22 pass — no-SDK graceful null + trace, `ODRYSS_WINDOWS_KITS_DIR`
  override, classic-root discovery via `ProgramFiles(x86)`, incomplete-newest
  vs complete-older version preference, probe trace content, repair no-op
  without registry, remediation text, ctype.h diagnosis, exported surface.
- NOT testable from the Linux sandbox: an actual Windows SDK scan, the
  registry write, and the MSBuild path — these need the user's machine; the
  probe trace makes the next failure log self-explanatory.

## v0.9.4 — bootstrap stage-4 repair (Windows SDK gate + captured CMake output)

Your v0.9.3 run got through prerequisites, the 172.8 MB CEF download and the
UI build (v0.9.2/v0.9.3 fixes verified on RAWRITZME), then died at step 4/5:
CMake configure failed within ~5 seconds and **neither log contained the
actual CMake error**. Two compounding problems:

1. **No Windows SDK on the machine.** The transcript showed both SDK registry
   keys missing (`Windows Kits\Installed Roots`, `Microsoft SDKs\Windows\v10.0`)
   and the 3-source SDK probe found nothing. With MSVC 14.51 installed but no
   SDK, CMake's compiler-identification try-compile fails almost instantly
   (MSBuild cannot resolve `kernel32.lib`). v0.9.3 classified a missing SDK as
   `[warn] ... usually fine` — it is a hard requirement for linking any native
   Windows program.
2. **The real error was invisible.** `Start-Transcript` records PowerShell
   output but native executables write straight to the console, so the raw
   `cmake -B ...` call left no trace in `bootstrap.log(.transcript)`. The
   failure banner showed a generic checklist that even listed "Visual Studio
   18 2026 not installed" while VS had just been detected fine.

### Fixed

- **build.ps1**: CMake is invoked with an explicit `-S <repo>`; configure and
  build output is captured live to `build\cmake-configure.log` /
  `build\cmake-build.log` AND echoed to the console; on failure the script
  prints the captured error tail plus a targeted diagnosis (SDK missing /
  generator / CMake 4 compat / locked files) instead of the generic checklist.
- **bootstrap.ps1**: the Windows SDK is a hard stage-1/5 prerequisite — with
  exact VS Installer instructions printed *before* any multi-minute download.
  Registry probes are silenced (missing keys are the normal no-SDK case; the
  old `PS>TerminatingError(Get-ItemProperty)` transcript lines are gone).
- **bootstrap-common.psm1**: `Get-OdryssWindowsSdkInfo` now VALIDATES every
  candidate SDK tree (`Include\<v>\um` + `Include\<v>\ucrt` +
  `Lib\<v>\um\x64\kernel32.lib`) so half-installed SDKs no longer pass;
  new `Invoke-OdryssCmakeStep` / `Get-OdryssCmakeDiagnosis` /
  `Show-OdryssSdkRemediation` / `Show-OdryssCmakeFailure` helpers.
- **Source tree completeness restored and guarded**: the working tree had
  lost `src/extensions/extension_manager.cpp/.h` and `ui/extensions/` —
  files that shipped in v0.9.3 and are still compiled by `CMakeLists.txt`
  (an instant `Cannot find source file: src/extensions/extension_manager.cpp`
  configure failure mode). The v0.9.4 tree is verified to contain every
  file referenced by CMakeLists.txt and tsconfig.json, `bootstrap.ps1`'s
  incomplete-tree guard now checks the extensions files explicitly, and the
  fix overlay re-includes them so a partially extracted v0.9.3 tree is
  repaired in place.

### Added

- `ODRYSS_SKIP_SDK_CHECK=1` escape hatch for non-standard SDK locations
  (documented in `docs/TROUBLESHOOTING.md`).
- New diagnostic log files: `build\cmake-configure.log`, `build\cmake-build.log`.

## v0.9.3 — bootstrap step 3 repair + automatic GitHub update system

Your v0.9.2 run got through prerequisites and the 172.8 MB CEF download
(both fixed in 0.9.2 — stages 1/5 and 2/5 passed on RAWRITZME), then died at
step 3/5: npm printed the deprecation *warning* `tsc@2.0.4` on stderr and
Windows PowerShell 5.1 turned that line into a terminating error because
`build_ui.ps1` redirected native stderr under `$ErrorActionPreference =
'Stop'`. v0.9.3 fixes that bug class everywhere and adds the full automatic
update system.

### Fixed

- **build_ui.ps1 rewritten**: native commands run with a scoped
  `ErrorActionPreference=Continue` and are judged by `$LASTEXITCODE`, so
  npm/tsc *warnings* can no longer kill the bootstrap. `npx` now resolves
  the real compiler package (`npx --yes -p typescript@5 tsc`) instead of the
  deprecated 2017 `tsc` shim (2.0.4) — TypeScript 5.9.3 was verified to
  compile the whole UI.
- **Missing extensions page created** (`ui/extensions/`): `tsconfig.json`
  referenced `ui/extensions/extensions.ts`, which did not exist — the UI
  build would have failed with TS6053 right after the stderr fix. The page
  wires the existing `extensions.*` bridge methods (list/enable/disable/
  import/remove) to the menu's Extensions entry.
- Same PS 5.1 stderr trap fixed in `build.ps1` (Pillow probe) and
  `push-to-github.ps1` (`git remote`).

### Added — automatic GitHub update system (docs/AUTO_UPDATER.md)

- **Update service** (`src/update/`, CEF-free core + WinHTTP/BCrypt Windows
  platform layer): periodic + manual checks against GitHub Releases
  (anonymous, no embedded tokens), strict semver comparison, stable/beta
  channels, offline cache with 30-min/6-h throttling, rate-limit handling.
- **Download verification**: manifest validated field-by-field, package
  streamed with incremental SHA-256, cross-checked against manifest AND
  checksums.txt, URL allow-list pins downloads to the configured repository.
- **Safe installation**: staged package + detached `apply_update.ps1`
  (zip-slip protected extraction, layout validation, backup, swap, health
  check, automatic rollback). User data in `%LOCALAPPDATA%\ODRYSS` is never
  touched.
- **UI**: Settings > Updates + About ODRYSS (version, channel, auto-check/
  download/notify, check button, live status: available -> downloading with
  progress -> staged -> Restart and update -> confirmation); toolbar update
  pill; menu "Check for updates".
- **Release pipeline** (`.github/workflows/release.yml`): tag `vX.Y.Z` ->
  build + tests + package + checksums + manifest -> DRAFT release; you
  publish it manually (docs/RELEASING.md).
- 15 new unit tests (semver, URL guard, manifest, release selection);
  full suite 54/54 green.

## v0.9.2 — bootstrap repair (first-run installer that actually works)

v0.9.1 still failed on real machines: the CEF download died whenever curl
could not connect (its stderr output crashed the script before the fallback
could run), the installer mis-labeled Visual Studio 2026 as "VS 2022" and
then configured CMake for a VS 2022 generator that does not exist on that
machine, and CEF 158 no longer ships `cef_sandbox.lib` at all - so even a
successful download and configure would have failed at link time. v0.9.2
repairs the whole first-run path.

### Fixed

- **CEF downloader rewritten** (`scripts/common/bootstrap-common.psm1` +
  `scripts/fetch_cef.ps1`): four interchangeable methods tried in order
  (Windows BITS service, .NET streaming, curl.exe, Invoke-WebRequest), so no
  single broken tool (e.g. Schannel curl timing out) can kill the download.
  Verified HTTP-Range resume with If-Range/ETag protection, temporary .part
  files (never blind appends), configurable timeouts, retries with backoff,
  live progress, and the method actually used is reported. Full archive
  validation before use: exact size vs Content-Length, bzip2 magic bytes,
  complete tar listing (catches truncation/CRC corruption), and a
  path-traversal scan of every entry. Invalid archives are quarantined, not
  installed; valid existing CEF installs are never touched by failed runs;
  completed archives are kept in `third_party\cache\` for later re-runs.
- **Visual Studio 2026 (v18) support**: vswhere-based detection now names
  the product correctly ("Visual Studio 2026 (18.x)"), verifies cl.exe for
  Hostx64/x64, and `build.ps1` selects the matching CMake generator
  ("Visual Studio 18 2026" for CMake >= 4.2, "Visual Studio 17 2022"
  otherwise). Stale build caches from a different generator are re-configured
  automatically.
- **Windows SDK detection**: three sources (vswhere, registry, Windows Kits
  filesystem) replace the single registry lookup that produced false
  "SDK registry entry not found" warnings.
- **CEF 158 sandbox model fixed** (Windows): CEF 158 binary distributions no
  longer ship `cef_sandbox.lib`; linking it would break every build. ODRYSS
  now builds as `odryss.dll` exporting `RunWinMain` and launches through
  CEF's `bootstrap.exe` (copied to `odryss.exe`, which loads `odryss.dll`),
  passing the sandbox info object into `CefExecuteProcess`/`CefInitialize`.
  The Chromium sandbox stays fully enabled; a null sandbox handle aborts with
  an explicit error instead of silently degrading protection.
- **fetch_deps.ps1 / fetch_filters.ps1** now use the same resilient
  downloader, validate what they fetched (zip magic, sqlite3.c/h presence,
  Adblock header) and replace previous installs only after validation, with
  backup/restore.
- **push-to-github.ps1**: removed a trailing comma that made Windows
  PowerShell 5.1 fail to parse the script.
- Logging: every bootstrap stage writes start/completion plus duration to
  `build\bootstrap.log` (plus a full transcript file); failures print the
  classified reason (network vs HTTP vs interrupted vs corrupt archive) and
  concrete recovery instructions.

### New

- `scripts/tests/` - an automated test suite (65 checks + 4 real-CDN probes)
  covering download/resume/fallback, corrupt and truncated archives, unsafe
  archive entries, install protection and replacement, PE architecture
  checks, VS generator mapping and error classification. Runs on Windows
  PowerShell 5.1+ and PowerShell 7+ (Linux CI).
- End-to-end verified against the real CEF CDN: HEAD metadata probe, full
  181 MB download, integrity check (1013 entries), extraction and install
  validation all pass.

### Unchanged

- CEF 158.0.7 / Chromium 158 pin, engine features, UI, security properties.
  The Windows client is now a DLL + bootstrap launcher pair instead of a
  single monolithic exe (required by CEF 158's sandbox model).

## v0.9.1 — "make the first build survive real Windows"

The v0.9.0 source drop assumed a warm, pre-configured build machine. On a
stock Windows 11 PC almost every step could fail before the compiler even
ran. v0.9.1 is about the first-run path.

### New

- `START-HERE.bat` (repo root): double-click entry point. Bypasses the
  Windows execution policy, runs the full pipeline and pauses at the end so
  errors cannot scroll away.
- `scripts/bootstrap.ps1`: checks prerequisites (VS 2022 C++ workload, CMake
  including the copy bundled inside Visual Studio, SDK, optional tools) with
  plain-language install instructions and links, then fetches CEF/SQLite/
  filter lists, builds the UI, compiles, runs the 39 unit tests and offers to
  launch the browser. Everything is logged to `build\bootstrap.log` — the
  file to send back when something fails.
- Brand icon binaries (`assets/branding/*.png`, `odryss.ico`) are now part of
  the source package, so the resource compiler succeeds without Python +
  Pillow. Python is only needed to *regenerate* the assets from
  `scripts/make_icons.py`.

### Fixed

- `fetch_cef.ps1`: the ~181 MB download no longer looks frozen
  (`$ProgressPreference` silenced; now uses the Windows built-in `curl.exe`
  with retry + resume, falling back to `Invoke-WebRequest`), verifies archive
  size, reuses a complete archive after a failed extraction, cleans partial
  installs before moving, and prints a manual-download fallback with the
  exact URL and target path.
- `fetch_deps.ps1`: SQLite directory cleanup on retry, Python/Pillow made
  properly optional (icons are committed), clearer manual-fix hints.
- `build.ps1`: discovers the CMake bundled with Visual Studio, explains the
  most common configure/build failures instead of dying silently.
- `check_env.ps1`: split into REQUIRED vs OPTIONAL with a fix instruction
  printed next to every failing item.
- Docs: README/BUILD quick starts rewritten around `START-HERE.bat`; the
  manual path now carries `-ExecutionPolicy Bypass`; TROUBLESHOOTING gained a
  "First run on Windows (the classics)" section; BUILD.md warns about
  OneDrive-synced and very deep repo locations.

### Unchanged

- Engine, features and architecture are exactly v0.9.0 (CEF 158.0.7 /
  Chromium 158, 39/39 unit tests, same source tree).

## v0.9.0 — first working build

Full feature set as described in README.md / docs/ARCHITECTURE.md: Chromium
158 rendering, tabs, bookmarks/history/settings/downloads persistence
(SQLite WAL), EasyList/EasyPrivacy ad and tracker blocking, private windows,
unpacked extension loading, internal pages served over a loopback-only HTTP
server, diagnostics page. Verified end-to-end on Linux (39/39 tests, runtime
smoke test under Xvfb); Windows-specific paths were compile-verified only and
are covered by `tests/manual/MANUAL_TESTS.md`.
