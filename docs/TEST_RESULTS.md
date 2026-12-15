# Test results (repair pass)

## Executed here
| Check | Command | Result |
|---|---|---|
| TypeScript compile (strict) | `tsc -p tsconfig.json` (tsc 7.0.2) | 0 errors; `ui/**/*.js` regenerated. `build_ui.ps1` pins `typescript@5`; output of untouched files was identical to the committed JS. |
| UI regression + security tests | `cd tests/ui && npm install && npm test` | 9/9 pass. The same 9 tests all fail against the original v0.9.8 UI. |
| `IsTabUrlAllowed` logic | standalone g++ harness (function copied verbatim) | pass: accepts http(s)/odrss/view-source:http(s)/chrome://gpu; rejects javascript:, data:, blob:, mixed-case/whitespace variants, empty |
| `clipboard_linux.cpp` | `g++ -std=c++17 -Wall -Wextra -c` | compiles, no warnings |
| Visual check | Playwright/Chromium screenshots with a mocked bridge | chrome toolbar (1100px), error page and extensions page render as intended |

What the UI tests cover: start/bookmarks/history/extensions/suggest/chrome rendering of malicious-looking titles as text (no elements, no inline handlers, no script run); javascript:/data: entries are not opened; bookmark export is valid JSON equal to the tree; history clear empties the search field; suggest loads the bridge first and calls `suggestReady`/`suggestPick`; exactly one active tab, even with a legacy payload; privacy badge location and abbreviation; main-menu anchoring/clamping; all referenced CSS/JS files exist.

## NOT executed (could not be run here)
* CEF/C++ build (`scripts/build.ps1`): needs the CEF SDK, Windows toolchain, SQLite. Changed native files: `src/cef/client_handler.cpp`, `src/bridge/bridge_api.cpp`, `src/platform/clipboard*.{h,cpp}`, `CMakeLists.txt`.
* C++ unit tests (`odryss_tests`): need `third_party/sqlite`; none of them cover the changed files.
* Runtime tests in a real ODRYSS window: native context menu, `tabs.list` active flag after session restore, suggest overlay clicks, DPI/maximize behaviour of menus.
* The wider regression areas (downloads pause/resume, updater, permissions, session restore, sleeping tabs) were not re-run.

## Steps to finish verification on Windows
1. `scripts\bootstrap.ps1` then `scripts\build.ps1` (fix any compile errors in the files above first).
2. `ctest` / run `odryss_tests`.
3. `cd tests\ui; npm install; npm test`.
4. Manual: right-click a link, image, selected text and a text field; restart with 3 tabs (one pinned) and confirm one active tab; type 3+ characters in the omnibox and click a suggestion; try a bookmark titled `<img src=x>`.
