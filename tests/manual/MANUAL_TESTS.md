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

## 11. Telegram and Signal integrations
- [ ] Telegram menu command opens the side panel; hide/show and resize preserve
      the active tab and do not create ordinary history entries
- [ ] Sign in to Telegram, restart ODRYSS, and confirm the separate Telegram
      context retains the session without sharing ordinary browser cookies
- [ ] Confirm the Telegram panel is unavailable in private windows
- [ ] Test Telegram internal navigation, external links, redirects, popups,
      notification requests, camera/microphone requests, and display capture
- [ ] Test a Telegram download and confirm the one-off Save As prompt appears
- [ ] Install the supported `signal-cli` version separately and configure its
      executable path in Settings; confirm missing-path errors are readable
- [ ] Link a test Signal account by scanning the locally rendered QR from the
      primary device; refresh accounts, contacts, and groups
- [ ] Send and receive direct and group text messages; confirm malicious-looking
      message text renders literally and attachment notices do not download data
- [ ] Stop ODRYSS while Signal is running; confirm the child process exits and
      the linked device remains available after restarting
- [ ] On POSIX, confirm the Signal data directory is mode 0700; inspect logs and
      history for pairing URIs, message bodies, or account credentials
- [ ] Repeat supported messaging checks on Windows and Linux before release

## 12. Security spot checks
- [ ] Remote page cannot call window.odryss.request (bridge rejects
      non-internal frames) — check cef log for the rejection line
- [ ] Certificate error page appears for a bad-cert site and cannot be
      bypassed
- [ ] `view-source:` of an internal page does not leak bridge access
