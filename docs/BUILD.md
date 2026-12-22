# Building ODRYSS

## Requirements

| Component | Version | Notes |
| --- | --- | --- |
| Windows | 10/11 x64 | Primary target |
| Visual Studio 2022 **or** 2026 | 17.x / 18.x | Desktop development with C++ workload; detected via vswhere |
| CMake | 3.19+ (4.2+ for VS 2026) | VS-bundled CMake is found automatically |
| Windows SDK | 10.x / 11.x | Installed with the VS C++ workload |
| Node.js | 18+ for UI build; 22.12+ for UI tests | CI runs UI regression tests on Node 22 |
| CEF | 158.0.7+g8900448+chromium-158.0.8127.108 | windows64 minimal (~181 MB download) |
| SQLite | 3.55 amalgamation | Public domain, fetched by script |
| Git | any | Optional but recommended |

The pinned CEF version can be changed with
`scripts\fetch_cef.ps1 -Version <other-version>` — newer stable CEF branches
from https://cef-builds.spotifycdn.com should work unchanged; the API surface
used is stable across M128+ (Chrome bootstrap era).

Linux x64 is supported by the same source tree (g++ 12+, CMake, GTK3 runtime
at run time). The CEF Linux sandbox helper is not shipped in the binary
distribution, so Linux runs use `--no-sandbox` (see SECURITY.md).

## Step-by-step (Windows)

**Fast path — double-click `START-HERE.bat`** in the repo folder. It runs
`scripts\bootstrap.ps1` (with the execution policy already handled), which
does everything below: checks prerequisites with plain-language instructions,
fetches CEF/SQLite/filter lists, builds the UI, compiles, runs the unit tests
and offers to launch the browser. Full log: `build\bootstrap.log`.

The manual path is exactly what the script does, step by step:

```powershell
cd C:\dev\odryss   # or wherever the repo is; run everything from the repo root

# 1. Environment check (prints what is missing, with install links)
powershell -ExecutionPolicy Bypass -File scripts\check_env.ps1

# 2. CEF binary distribution -> third_party\cef (~181 MB download)
powershell -ExecutionPolicy Bypass -File scripts\fetch_cef.ps1

# 3. SQLite amalgamation + filter lists + TypeScript UI build
powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1

# 4. Configure + build (Release by default)
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Release

# 5. Native unit tests (the executable reports the current pass count)
.\build\Release\odryss_tests.exe

# 5a. UI regression tests
cd tests\ui
npm ci
npm test
cd ..\..

# 6. Run ODRYSS
.\build\Release\odryss.exe

# 7. Release package (exe + CEF runtime + UI + assets + licenses)
powershell -ExecutionPolicy Bypass -File scripts\package.ps1 -Config Release
```

Where the repo lives matters:

- Use a **short local path** such as `C:\dev\odryss`. Deep nesting plus the
  CEF build tree can exceed the historical 260-character path limit and break
  the compiler or `tar` extraction.
- Avoid **OneDrive/Dropbox-synced folders** (Desktop/Documents often are):
  sync file locks cause random build failures.
- `powershell -File` alone is blocked by the default Windows execution policy
  ("running scripts is disabled on this system"); either keep the
  `-ExecutionPolicy Bypass` prefix or just use `START-HERE.bat`.

Debug build: `powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Debug`. The Debug
configuration links the Release `libcef.dll` (the CEF minimal distribution
does not ship a Debug binary); debugging your own code works, stepping into
libcef does not.

## What the build produces

```
build\Release\
  odryss.exe          the launcher (CEF bootstrap - loads odryss.dll, sandbox enabled)
  odryss.dll          the browser client module (all ODRYSS code)
  odryss_tests.exe    unit test binary (no CEF linkage)
  libcef.dll ...      CEF runtime (copied by the build)
  locales\ ...        Chromium locale resources
  ui\                 internal pages (chrome UI, start, settings, ...)
  assets\filters\     EasyList / EasyPrivacy + attribution
```

The sandbox is **enabled by default**. CEF 158 no longer ships the old
`cef_sandbox.lib`; the supported sandbox path for binary distributions is
the bootstrap model: `build.ps1` compiles ODRYSS as `odryss.dll` exporting
`RunWinMain`, and CEF's `bootstrap.exe` (copied to `odryss.exe` after the
build) creates the sandbox info object, loads the DLL and hands the handle
to `CefExecuteProcess`/`CefInitialize`. The sandbox cannot be turned off by
running the DLL directly - a missing sandbox handle aborts with an explicit
error.

## Build options

| Option | Default | Meaning |
| --- | --- | --- |
| `-DODRYSS_ENABLE_SANDBOX=ON/OFF` | ON | Sandbox-enabled bootstrap build (recommended; OFF is not supported by fetch/build scripts) |
| `-DODRYSS_BUILD_TESTS=ON/OFF` | ON | Build `odryss_tests` |
| `-DODRYSS_VERSION=x` | 0.9.15 | Embedded version string; release CI sets it from the stable or beta tag |

## CI notes

- CMake generator: auto-selected from the detected Visual Studio -
  "Visual Studio 18 2026" (VS 2026, needs CMake 4.2+) or "Visual Studio
  17 2022" (VS 2022); Unix Makefiles (Linux).
- CEF is found through `third_party/cef/cmake/FindCEF.cmake` via `CEF_ROOT`.
- The `libcef_dll_wrapper` static library is built by the CEF distribution's
  own CMakeLists (compiled with the same /MT flags on Windows).
- Linux links `libcef.so`, `X11`, `dl`, `pthread`.
- The bootstrap download pipeline is covered by `scripts\tests\run-download-tests.ps1`
  (65 automated checks; see `scripts/tests/README.md`).

## Rebuilding the UI

The TypeScript sources under `ui/` are compiled with `tsc -p tsconfig.json`
into `.js` files by `scripts\build_ui.ps1` (Node.js required; the compiled
`.js` output is committed too, so Node is only needed after editing a `.ts`
file). The build copies `ui/` next to the executable.

## Verifying the build

1. `odryss_tests.exe` completes with zero failures.
2. `cd tests/ui && npm ci && npm test` completes with zero failures.
3. Launch `odryss.exe`: the start page shows the ODRYSS logo, "Ad and tracker
   blocking active" in the footer (after filter lists load), and the
   downloads badge appears in the toolbar.
4. Navigate to a real site (e.g. `example.com`) — the omnibox updates, the
   blocked counter increments on ad-heavy pages.
5. `odrss://diagnostics` (address bar: the internal pages live on the
   embedded localhost UI server; `chrome://diagnostics` style addresses are
   rewritten) shows versions, startup timings, and live per-process memory.
