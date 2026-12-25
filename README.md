<p align="center">
  <img src="assets/branding/logo_512.png" alt="ODRYSS" width="128">
</p>

<h1 align="center">ODRYSS</h1>

<p align="center">
  <strong>A desktop web browser for Windows and Linux, built on C++ and the Chromium Embedded Framework.</strong><br>
  Dark. Fast. Controlled.
</p>

<p align="center">
  <img alt="Version" src="https://img.shields.io/badge/version-0.9.14-ff8738?style=flat-square">
  <img alt="Engine" src="https://img.shields.io/badge/engine-CEF%20158-4a9eff?style=flat-square">
  <img alt="Language" src="https://img.shields.io/badge/C%2B%2B-17-00599c?style=flat-square">
  <img alt="Platform" src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-2ea043?style=flat-square">
  <img alt="License" src="https://img.shields.io/badge/license-BSD--3--Clause-8957e5?style=flat-square">
</p>

---

## Overview

ODRYSS is a working desktop browser, not a mockup. It runs on the real
Chromium engine through CEF, draws its own dark interface in HTML/CSS, and
keeps a native C++ layer for everything a browser has to do itself: windows,
tabs, downloads, privacy filtering, updates and crash-safe storage.

The design goal is a browser that stays small and predictable: a frameless
native window, one Chromium view per tab, a hand-written UI instead of a
Chromium fork, and no telemetry.

## Features

| Area | What you get |
| --- | --- |
| Engine | CEF 158.0.7 / Chromium 158.0.8127.108, GPU compositing, sandboxed subprocesses |
| Interface | Custom dark UI (HTML/CSS/TypeScript) inside a frameless `CefWindow`; drag the title strip, double-click it to maximize |
| Tabs | Multiple tabs with sleeping (unloads idle tabs, audio/download aware), restore, duplicate, reopen closed |
| Browsing | Find in page (`Ctrl+F`: highlights all matches, match counter, Enter/Shift+Enter, Esc), per-site zoom (`Ctrl+Plus`/`Ctrl+Minus`/`Ctrl+0`, 25–500 %, remembered per host) |
| Privacy | Native EasyList/EasyPrivacy ad and tracker blocking (113k+ rules), per-site allowlist, permission prompts, tracker counter |
| Data | SQLite (WAL) stores bookmarks, history, downloads, sessions and settings locally; ODRYSS has no telemetry or browsing-history uploads |
| Downloads | Manager with pause/resume, progress and open/reveal |
| Extensions | Loads unpacked MV2/MV3 folders through Chromium's `--load-extension` (subset — see [docs/EXTENSIONS.md](docs/EXTENSIONS.md)) |
| Private windows | Separate request context with memory-only storage |
| Updates | Windows updater: **Ed25519-signed manifests** (pinned public key; signature checked before parsing), SHA-256-verified package, URL-allowlisted, with backup, health check and automatic rollback; Linux updates are manual |
| Crash safety | Crash handler writes a minidump + crash record; an unclean shutdown is detected via a running marker, the session is restored even if restore is off, and the UI says so |
| Diagnostics | `odrss://diagnostics` with live process memory and the last crash record; `odrss://about`, `settings`, `history`, `downloads`, `bookmarks` |

## Quick start (Windows)

Requirements: **Windows 10/11 x64** and **Visual Studio 2022 or 2026 Community**
with the **Desktop development with C++** workload (~8 GB). Everything else is
downloaded by the build script.

**One click:**

1. Double-click **`START-HERE.bat`**.

That script checks every prerequisite with plain-language fixes, downloads CEF
(~181 MB, resumable), SQLite and the filter lists, builds the UI, compiles the
browser, runs the unit tests and offers to launch it. A full log is written to
`build\bootstrap.log`.

**Manual path** (from the repository root):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\check_env.ps1
powershell -ExecutionPolicy Bypass -File scripts\fetch_cef.ps1
powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Release
.\build\Release\odryss_tests.exe
.\build\Release\odryss.exe
```

The build produces `build\Release\odryss.exe` (the CEF bootstrap launcher) and
`build\Release\odryss.dll` (the browser itself, loaded in the same process).

## Build (Linux)

Same source tree, CMake only:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/odryss --no-sandbox
```

A desktop session (or Xvfb) is required; see
[docs/LIMITATIONS.md](docs/LIMITATIONS.md) for the known differences.

## Repository layout

```
src/
  app/        process entry points (Windows bootstrap, Linux main)
  bridge/     JS <-> C++ bridge API (tabs, window, nav, find, zoom, settings, ...)
  cef/        CefClient handlers, MainWindow, TabManager, WindowManager
  navigation/ omnibox classification, search engines, per-site zoom math
  platform/   paths, process stats, window drag, crash handler (win/linux)
  privacy/    filter-list engine and per-site allowlist
  storage/    SQLite database, bookmarks, history, downloads, sessions
  update/     update config, signed manifest parsing, Ed25519, verification, installer
  util/       JSON, logging, strings, embedded loopback HTTP server
  tools/      odryss_sign (Ed25519 keygen/sign/verify), odryss_update_probe
ui/           HTML/CSS/TypeScript for the chrome and every internal page
assets/       branding (logo, icon), filter-list attribution, third-party notices
resources/    Windows resource script, manifest, icon
scripts/      one-click bootstrap, fetch/build/package helpers, update tools,
              test-updater.ps1 and test-crash.ps1 end-to-end tests
tests/        unit tests (C++, 71 cases) and UI/script harnesses
docs/         architecture, build, security, release and limitation docs
third_party/  tweetnacl/ vendored (public domain, committed);
              cef/ and sqlite/ fetched by scripts - not committed
```

CEF, SQLite and the filter lists are **not** committed: `scripts/fetch_cef.ps1`,
`scripts/fetch_deps.ps1` and `scripts/fetch_filters.ps1` download them, and the
build does not start without them. TweetNaCl is small enough to be vendored
directly in `third_party/tweetnacl/` (see its `README.md` for provenance).

## Tests

```powershell
.\build\Release\odryss_tests.exe
```

71 unit tests covering URL handling, the update manifest/selector/URL
allow-list, Ed25519 signatures, semver ordering, JSON escapes, the privacy rule
engine, zoom math and config defaults. They run in CI on every push
(`.github/workflows/build.yml`).

Two end-to-end tests drive the real built browser on Windows:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-updater.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-crash.ps1
```

- **test-updater.ps1** (offline): builds a throwaway signing key, a signed
  release and a loopback GitHub-API stand-in; verifies valid signatures,
  rejects tampered or wrong-key manifests, and runs the real update swap,
  relaunch and health check. Release CI installs Setup.exe into an isolated
  per-user directory before running this test.
- **test-crash.ps1** (21 checks): deliberately crashes the browser
  (`ODRYSS_TEST_CRASH`), checks the crash record + minidump + running marker,
  verifies the next start force-restores the session and shows the one-time
  notice, then checks clean shutdown removes the marker.

## Documentation

| Document | Content |
| --- | --- |
| [docs/BUILD.md](docs/BUILD.md) | Full build instructions and troubleshooting |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Modules, process model, window/UI layer, bridge |
| [docs/SECURITY.md](docs/SECURITY.md) | Sandbox, security boundaries, privacy design |
| [docs/MESSAGING_INTEGRATION.md](docs/MESSAGING_INTEGRATION.md) | Telegram and Signal setup, capabilities, security boundaries and test gates |
| [docs/EXTENSIONS.md](docs/EXTENSIONS.md) | Extension support: what works, what does not |
| [docs/PERFORMANCE.md](docs/PERFORMANCE.md) | Benchmark procedure and measured results |
| [docs/AUTO_UPDATER.md](docs/AUTO_UPDATER.md) · [docs/UPDATE_SECURITY.md](docs/UPDATE_SECURITY.md) | Update system, signed manifests (Ed25519), offline test harness, threat model |
| [docs/RELEASING.md](docs/RELEASING.md) | Cutting a release (signing key secret, tag → draft → publish) |
| [docs/LIMITATIONS.md](docs/LIMITATIONS.md) | Known gaps, honestly listed |
| [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) | Common build and runtime problems |
| [docs/RELEASE-NOTES.md](docs/RELEASE-NOTES.md) | What changed in each version |

## Status

The latest published release is **v0.9.14**. Repository source targets **v0.9.15**, which remains a draft and has not passed installed-Setup startup/updater testing. Windows CI observed the app window close before the chrome UI loaded; the updater rolled back rather than reporting a successful update. See the [current test record](docs/TEST_RESULTS.md).

Version **0.9.14** adds a per-user Windows Setup.exe installer and an
installer-to-updater end-to-end check in release CI. The signed portable ZIP
remains the built-in updater package.

Version **0.9.13** added Telegram Web in a side panel and a text-focused Signal
page that uses a separately installed `signal-cli` companion process. Telegram
uses an isolated persistent browser context; Signal links by QR code and
supports direct and group text messaging. The browser also renders sites with
Chromium 158, handles multiple tabs, finds text in pages, remembers per-site
zoom, persists data, blocks ads/trackers, survives crashes without losing the
session, and installs its own Ed25519-signed updates. Known gaps are tracked in
[docs/LIMITATIONS.md](docs/LIMITATIONS.md) rather than hidden — extension
support is a subset of Chromium's, and Linux is maintained but less exercised
than Windows.

## Security

The CEF sandbox is always on (`--no-sandbox` is only used for the Linux
development run). Report vulnerabilities as described in
[SECURITY.md](SECURITY.md), not in a public issue.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Build, run the tests, and keep changes
consistent with the surrounding code.

## License

ODRYSS is released under the **BSD 3-Clause License** — see [LICENSE](LICENSE).
Third-party components keep their own licenses: CEF/Chromium (BSD), SQLite
(public domain), EasyList/EasyPrivacy (CC BY-SA/GPL, see
`assets/filters/ATTRIBUTION.txt`), TweetNaCl (public domain — see
`third_party/tweetnacl/README.md`) and the build-time TypeScript compiler
(Apache 2.0). The full list is in
[`assets/licenses/THIRD_PARTY_NOTICES.txt`](assets/licenses/THIRD_PARTY_NOTICES.txt).
