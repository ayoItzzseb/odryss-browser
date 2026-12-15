# ODRYSS v0.9.8 audit repair report

Scope: the 13 reported findings, each checked against the actual source before changing it.
Status key: **Fixed + tested** = covered by `tests/ui/ui.test.mjs` (jsdom) and/or a visual check;
**Fixed, native, not compiled** = C++ change that could not be built in the repair environment (no CEF SDK).

| # | Finding | Verified in source? | Root cause | Files changed | Status |
|---|---|---|---|---|---|
| 1 | Suggest popup has no bridge | Yes | `ui/suggest/index.html` loaded only `suggest.js` | `ui/suggest/index.html` | Fixed + tested (script order, `suggestReady`, `suggestPick`) |
| 2 | Error page unstyled | Yes | `error.css` never linked (also `.btn` needs `ipage.css`) | `ui/error/index.html` | Fixed + visual check |
| 3 | Extensions page unstyled | Yes | `.ext-*` classes defined nowhere | new `ui/extensions/extensions.css`, `ui/extensions/index.html`, `extensions.ts` | Fixed + visual check |
| 4 | Bookmark export writes `[object Object]` | Yes | bridge `JSON.parse`s replies; `bookmarks.tree` returns an object | `ui/bookmarks/bookmarks.ts` | Fixed + tested (valid JSON, round-trips to the same tree) |
| 5 | Start-page HTML injection | Yes | titles and `letter()` concatenated into `innerHTML` and an inline `onerror` | `ui/start/start.ts` (+ same hardening in bookmarks, history, downloads, extensions, settings, suggest, chrome, diagnostics) | Fixed + tested |
| 6 | Tracker badge on Downloads button | Yes | badge nested in `#btn-downloads` | `ui/chrome/index.html`, `chrome.ts`, `chrome.css` | Fixed + tested + visual check. New `#btn-privacy` shield button opens Settings. |
| 7 | Context menu at fixed 12px/72px | Yes, and worse | Native sent `x=-1,y=-1`; the chrome page is a 76px strip and cannot draw over the page | `src/cef/client_handler.cpp`, `src/platform/clipboard*`, `CMakeLists.txt`, `chrome.ts`, `index.html` | Fixed, native, not compiled. Now a native `CefMenuModel` menu. |
| 8 | Toolbar button sizing | Yes | fixed `width:30px` for all buttons; `#toolbar button` also outranked `#update-pill` | `ui/chrome/chrome.css` | Fixed + visual check |
| 9 | Main menu positioning | Yes | `left = btn.left - 180` vs 220px menu | `ui/chrome/chrome.ts` | Fixed + tested. **See limitation L1 (menu is clipped by the 76px strip).** |
| 10 | `globe.png` missing | Yes | asset never existed | `ui/chrome/chrome.ts` | Fixed + tested. Inline SVG data URI; the old inline `onerror` was also blocked by CSP. |
| 11 | Several tabs shown active at startup | Yes | bridge `tabs.list` had no `active`; UI guessed from `state`/`pinned` | `src/bridge/bridge_api.cpp`, `chrome.ts` | Fixed. UI side tested; native side not compiled. |
| 12 | History search box not cleared | Yes | `render("")` without resetting the input | `ui/history/history.ts` | Fixed + tested |
| 13 | No pointer cursor on rows | Yes | `.list-row` has no cursor | `ui/shared/ipage.css`, `bookmarks.ts` | Fixed. `.list-row.clickable` is applied only to rows that navigate, with keyboard focus support. |

## Additional issues found
* `tabs.create` had a comment promising a scheme check but no code. Bookmark/history URLs are website data, so a `javascript:` or `data:` entry could reach it. Added `IsTabUrlAllowed` (http, https, odrss, file, about:blank, view-source of http(s), chrome://gpu). Unit-checked standalone with g++; the bridge itself is not compiled here.
* The `odrss://` CSP (`script-src 'self' odrss:`) already blocks inline handlers, so the start-page payload could inject markup but not run script. The fix removes the injection regardless of CSP.
* Tab strip, bookmark bar, downloads page and diagnostics values used `innerHTML`/escaping or inline `onerror`. All now use DOM construction or escape.
* Start/bookmark pages skip entries whose scheme is not http(s)/odrss/file.
* Diagnostics `row()` did not escape values; now it does.
* Toolbar: the update pill ignored its own sizing and the omnibox could not shrink.

## Not done / limitations
* **L1 (resolved in v0.9.9, native part uncompiled): the main menu was cut off.** `#mainmenu` is drawn inside the chrome BrowserView, which `MainWindow` pins to `kChromeHeight = 76` DIP. The menu has about 12 rows and extends below that, so most of it is clipped. The right-anchoring and clamping fix (finding 9) is done, but the real fix is a native popup or a second overlay BrowserView (like the suggest popup). That is an architectural change, so I did not make it without asking.
* **L2: the native C++ changes were not compiled or run.** The CEF SDK and SQLite amalgamation are not in the repair environment. See `TEST_RESULTS.md` for the exact commands to run.
* **L3: Copy link / Copy image address exist only on Windows.** The Linux build has no clipboard backend, so those two items are compiled out there.
* **L4: no minimum window width.** The toolbar needs roughly 670px; below that the window buttons run off the right edge.

## v0.9.9 follow-up (reported after the first repair pass)
* Main menu invisible/behind the page: now rendered by the native overlay (`chrome.showMenu/hideMenu/menuPick`, `MainWindow::ShowMenuPopup`). Covered by UI tests; native code not compiled here.
* No sound anywhere: `ClientHandler::GetAudioParameters` returned true, which makes CEF divert audio to a handler that drops it. Now returns false.
* Cannot type in website fields: `OnPreKeyEvent` returned true for every key. Now returns true only for handled shortcuts.
