# ODRYSS manual test checklist (run on the Windows build)

Every item that touches Windows-only code paths must be executed once before
quoting any capability. Mark PASS/FAIL with notes; attach `odryss.log` on
failures.

## 1. Startup and shell
- [ ] `scripts\check_env.ps1` reports all OK
- [ ] Release build completes with no warnings treated as errors
- [ ] `odryss.exe` launches; window appears frameless with dark UI
- [ ] Taskbar icon is the ODRYSS logo (from the .rc icon)
- [ ] Window title shows the active page title
- [ ] Minimize / maximize / close buttons work (window.* bridge)
- [ ] Title-bar drag moves the window; double-click toggles maximize
- [ ] Edge resize works on the frameless window

## 2. Navigation
- [ ] `example.com` loads; omnibox shows the host
- [ ] Search text in the omnibox navigates to the default engine
- [ ] Ctrl+L focuses the omnibox and selects its content
- [ ] Back / forward / reload / stop / home work (buttons + shortcuts)
- [ ] Ctrl+R and F5 reload; Esc stops a loading page
- [ ] A broken domain shows the ODRYSS error page with retry
- [ ] view-source: works in a new tab

## 3. Tabs
- [ ] Ctrl+T opens a new start page; Ctrl+W closes the active tab
- [ ] Ctrl+Shift+T reopens the last closed tab
- [ ] Ctrl+Tab / Ctrl+Shift+Tab cycle tabs
- [ ] Tab close button, double-click pin/unpin
- [ ] Duplicate tab from the page context menu
- [ ] Pop-up links (target=_blank) open as background tabs; Ctrl+click opens
      background tabs; gesture-less popups are blocked (badge event)
- [ ] 20 tabs: strip stays responsive (scrolls)

## 4. Persistence
- [ ] Ctrl+D bookmarks the page; star turns orange; second Ctrl+D removes
- [ ] Bookmarks bar toggle shows/hides and persists across restart
- [ ] History records visits; search filters; range clears work
- [ ] Settings changes persist across restart (e.g. disable animations)
- [ ] Session restore: open 3 tabs, close app, relaunch -> tabs restored
- [ ] Private window leaves no history/settings/session rows

## 5. Privacy
- [ ] Ad-heavy site (e.g. a news site) increments the blocked badge
- [ ] Allowlist a site via settings; badge stops incrementing there
- [ ] Filter files absent -> browser still runs; diagnostics reports no rules
- [ ] Camera/mic request from a test page shows a prompt; remember works
- [ ] Notification request prompt appears; deny sticks per origin
- [ ] Clear browsing data (history + cookies) works

## 6. Downloads
- [ ] Download a file (e.g. a PDF): unique-name logic, no overwrite
- [ ] "Ask where to save" shows the native Save-As dialog
- [ ] Pause / resume on a large file; cancel stops it
- [ ] Open containing folder opens Explorer with the file selected
- [ ] Completion toast appears; list persists across restart

## 7. Extensions
- [ ] Import an unpacked MV3 extension (see EXTENSIONS.md test procedure)
- [ ] It loads after restart; content scripts run on a test page
- [ ] chrome://extensions shows it as loaded (Chromium registry view)
- [ ] Disable -> restart -> not loaded; remove deletes the folder

## 8. Tab sleeping
- [ ] Default 60 min policy: idle background tab sleeps (strip shows italic)
- [ ] Audio-playing tab never sleeps (audio indicator visible)
- [ ] Pinned tabs never sleep
- [ ] Selecting a sleeping tab wakes it and restores the URL
- [ ] Sleeping tab's memory is released (diagnostics page total drops)

## 9. Hardware acceleration
- [ ] Diagnostics page shows CEF/Chromium versions and startup timings
- [ ] Process list shows browser + GPU + network + utility + renderers
- [ ] GPU failure path: force `--disable-gpu` once -> browser still renders
      (software), logs the fallback, remains stable
- [ ] Play a 1080p video: no dropped frames reported (Windows stats)

## 10. Shutdown
- [ ] Closing the last window exits cleanly (no zombie processes)
- [ ] odryss.log records clean shutdown; exit code 0
- [ ] Second launch immediately after first works (no profile lock issues)
- [ ] Task manager shows no lingering odryss.exe after exit

## 11. Security spot checks
- [ ] Remote page cannot call window.odryss.request (bridge rejects
      non-internal frames) — check cef log for the rejection line
- [ ] Certificate error page appears for a bad-cert site and cannot be
      bypassed
- [ ] `view-source:` of an internal page does not leak bridge access
