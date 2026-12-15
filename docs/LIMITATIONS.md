# ODRYSS known limitations (v0.9.0)

This list is deliberately blunt. Items are grouped by cause; each states
what is missing, why, and where the fix is planned (ROADMAP.md).

## Environment-sensitive (verified in sandbox, expected OK on Windows)

1. **Chrome strip height under Xvfb.** CEF 158's BoxLayout does not apply
   delegate preferred sizes to BrowserViews in the WM-less Xvfb environment
   used for automated verification; the strip may render with extra height
   and the content area may resize late. The same layout renders correctly
   in CEF's own desktop demos; verify on the Windows build and, if the
   layout still misbehaves, the planned fix is the two-window dock
   (ROADMAP v0.10). The strip itself (tabs, omnibox, buttons) is fully
   functional regardless.

2. **Custom scheme rendering.** The Chrome bootstrap displays registered
   custom-scheme pages as source text even with correct `text/html`
   responses (verified with DevTools: `contentType` was correct while the
   DOM contained source text). Internal pages therefore use the embedded
   loopback HTTP server. If a future CEF fixes custom-scheme rendering, the
   `odrss://` handler is already in the tree.

## Feature gaps (implemented vs spec)

3. **Cosmetic filtering not applied.** The parser collects `##` rules and
   counts them, but network-only blocking is active. Planned v0.11.

4. **Third-party cookie blocking is a setting stub.** The setting exists;
   enforcement via the cookie manager is planned v0.11 (CEF cookie manager
   supports deletion; fine-grained third-party rejection needs the chrome
   runtime's network service knobs).

5. **Extension enable/disable requires a restart**; no Chrome Web Store;
   popups/`chrome://extensions` in Alloy windows are unverified. See
   EXTENSIONS.md.

6. **Sleeping a tab loses scroll position and forward history.** CEF has no
   freeze API; sleeping = close + remembered URL. Form state is lost.
   Mitigation (serialize full navigation state) is planned.

7. **Search suggestions are engine-dependent** (Google/DDG/Bing endpoints
   implemented; Startpage/Ecosia/Brave have no suggestion URL configured).

8. **Find-in-page, zoom UI, print** are not implemented yet (roadmap v0.10).

9. **Auth dialogs** (HTTP basic auth) cancel instead of prompting
   (`GetAuthCredentials` returns false); chrome runtime dialogs may still
   handle some cases. Planned.

10. **Download notifications are in-app toasts**, not Windows toast
    notifications.

## Platform notes

11. **Linux runs unsandboxed** (CEF binary distribution lacks a setuid
    helper). Windows sandbox is fully enabled.

12. **Linux window drag** (frameless title bar) is a stub — Alt+drag via the
    window manager works; the native move call is implemented for Windows.

13. **Favicons** are fetched per host on visit; sites without standard icon
    URLs get a letter tile. No third-party favicon services are used.

## Verification boundaries of this build

14. Compiled + unit-tested (39/39) in the Linux build sandbox against the
    real CEF linux64 headers, and run under Xvfb where navigation, the UI
    bridge, the privacy engine (113,999 rules loaded), downloads plumbing,
    and internal pages were exercised. **Windows-specific code paths (the
    sandbox linkage, window drag, file dialogs via CEF's Save-As, the .rc
    icon, process stats via Toolhelp) compile but were NOT executed** —
    they run for the first time on the Windows build machine. The manual
    test checklist in `tests/manual/MANUAL_TESTS.md` covers exactly those
    paths.

15. Performance numbers in PERFORMANCE.md are procedure + sandbox samples;
    desktop numbers must be measured with `benchmark.ps1` on real hardware
    before quoting anywhere.

## Menus and clipboard (v0.9.8 repair pass)
* The main menu is a native overlay popup (shares the suggestion overlay view); it closes on outside click, Escape, tab change or resize.
* Page audio plays normally, but CEF only reports audio streams while capturing them, so the tab audio indicator and audio-based sleep protection are inactive. A background music tab can therefore be auto-slept after the idle timeout (Settings > Performance: tab sleeping).
* "Copy link address" / "Copy image address" in the page context menu are Windows-only (no Linux clipboard backend).
