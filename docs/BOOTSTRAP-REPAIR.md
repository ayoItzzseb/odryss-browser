# ODRYSS bootstrap repair — v0.9.2

Root cause analysis, changes and verification evidence for the first-run
installer repair. Written after a real Windows 11 machine could not get past
"step 2/5 Fetching CEF" with v0.9.1.

## The machine that failed

Windows 11, Windows PowerShell 5.1, Visual Studio installed at
`C:\Program Files\Microsoft Visual Studio\18\Community` (= **Visual Studio
2026**, major version 18, MSVC v145), CMake 4.5.1, native curl 8.22.0
(Schannel TLS backend).

Key evidence from that machine:

- `curl` timed out against the CEF CDN **and** `example.com` (Schannel curl
  cannot connect on that network), while `Invoke-WebRequest` returned
  `200 OK` for a HEAD against the exact CEF URL — the .NET/WinHTTP stack
  works, curl does not.
- The installer printed `[ok] Visual Studio 2022` for the v18 install and
  `[warn] Windows 10 SDK registry entry not found`.

## Root causes (evidence-based)

1. **The Invoke-WebRequest fallback was unreachable dead code.**
   `fetch_cef.ps1` set `$ErrorActionPreference = "Stop"` and then ran
   `& curl.exe ... 2>&1 | ForEach-Object { ... }`. In Windows PowerShell 5.1,
   redirected native stderr becomes `ErrorRecord`s and under `Stop` the first
   stderr line (curl's `curl: (28) Connection timed out...`) raises a
   terminating error that escapes the script — **before** the fallback can
   run. That is exactly why bootstrap reported
   `CEF download/extract failed: curl: (28)...` with no fallback attempt.
2. **curl was the primary downloader** although it cannot connect on that
   machine; the working .NET stack was only a fallback that never ran.
3. **A hardcoded VS 2022 CMake generator** (`-G "Visual Studio 17 2022"`) on
   a machine with only VS 2026: configure would fail with
   `Could not find any instance of Visual Studio` even after a successful
   CEF download. VS 2026 is fully supported — the installer just did not
   know it (folder "18" was mislabeled "Visual Studio 2022").
4. **CEF 158 ships no `cef_sandbox.lib`** (verified against the real
   windows64 minimal archive: `Release/` contains `libcef.dll`, `libcef.lib`,
   `chrome_elf.dll`, `bootstrap.exe` — no sandbox lib). v0.9.1 linked
   `${CEF_BINARY_DIR_RELEASE}/cef_sandbox.lib`, so the link step would fail
   with LNK1104 on every machine. Per CEF's sandbox_setup documentation
   (M138+), the sandbox-enabled path for binary distributions is the
   bootstrap model: client as a DLL exporting `RunWinMain`, launched via
   CEF's `bootstrap.exe`, which creates the sandbox info object and passes
   it to `CefExecuteProcess`/`CefInitialize`. A standalone exe is only
   possible with the sandbox disabled — not acceptable for ODRYSS.
5. **Weak archive handling**: any partial curl download ≥ 100 MB was
   "reused" as a complete archive → extraction failed → repeated failures;
   `-C -` resumed without validating the server's Range support; a wrong or
   truncated archive replaced a previously valid CEF install
   (`Remove-Item $dest` ran before validation).
6. **Single-source Windows SDK check**: only the `KitsRoot10` registry value
   was consulted → false warnings on healthy machines.
7. **Small syntax landmines**: `push-to-github.ps1` had a trailing comma in
   its param block (Windows PowerShell 5.1 fails to parse it; PowerShell 7
   tolerates it), and string interpolation like `"$method: ..."` parsed as an
   invalid scoped variable.

## What changed

- `scripts/common/bootstrap-common.psm1` (new): shared library —
  logging with file sink, multi-method downloader (Bits → Net → Curl → Iwr)
  with validated Range resume + If-Range/ETag, tar helpers (integrity
  listing, traversal scan), bzip2 magic check, PE machine check, CEF
  distribution validation, vswhere-based VS discovery (18 = VS 2026,
  17 = VS 2022), multi-source Windows SDK detection, CMake generator
  helpers, error classification.
- `scripts/fetch_cef.ps1` (rewritten): staged pipeline — existing install
  check → HEAD metadata (with meta sidecar fallback) → archive triage
  (reuse / convert to resume base / quarantine) → resilient download →
  full validation (size, magic, tar integrity, traversal) → extraction into
  a staging dir → distribution validation (required files, PE x64, platform)
  → protected install with backup/restore. Cache kept in
  `third_party\cache\`; `.part` files preserved for resume; quarantined
  files kept as `*.invalid-*`.
- `scripts/fetch_deps.ps1`: SQLite zip through the shared downloader,
  zip magic + content validation, staging + backup/restore install,
  testability params (`-RepoRoot`, `-AmalgamationUrl`, `-SkipFilters`,
  `-SkipUi`).
- `scripts/fetch_filters.ps1`: shared downloader + Adblock-header and size
  validation; optional dependency (warnings, never fatal).
- `scripts/check_env.ps1`: version-accurate VS naming, cl.exe verification,
  CMake generator pre-check, multi-source SDK detection.
- `scripts/build.ps1`: generator selected from the detected VS major
  version, generator support verified against `cmake --help`, stale caches
  re-configured automatically, better failure hints.
- `scripts/bootstrap.ps1`: module-based checks, per-stage start/done
  logging with durations, explicit exit-code checks, accurate VS output.
- `START-HERE.bat`: wording (VS 2022 or 2026).
- `scripts/push-to-github.ps1`: param-block comma removed.
- `CMakeLists.txt` + `src/app/main_win.cpp` + `resources/win/odryss.rc`:
  bootstrap sandbox model (Windows client = `odryss.dll` exporting
  `RunWinMain`; `bootstrap.exe` copied to `odryss.exe` post-build; rc icon
  include path made robust; version bumped to 0.9.2). Linux branch unchanged.
- `scripts/package.ps1`: ships `odryss.dll` alongside the launcher exe.
- `scripts/tests/` (new): failure-injection HTTP server + 65 automated
  checks (+ 4 real-CDN probes); see `scripts/tests/README.md`.
- Docs: README, BUILD, TROUBLESHOOTING, RELEASE-NOTES updated.

## Verification evidence

All runnable on demand:

- `scripts\tests\run-download-tests.ps1` → **65 passed, 0 failed** (Linux
  CI sandbox, PowerShell 7.4). Includes: syntax parse of every PowerShell
  file, resume from a real mid-body interruption, no-Range restart,
  truncated-archive recovery, corrupt-archive quarantine, install
  preservation on failure, invalid-distribution rejection, forced swap,
  PE x64/x86 detection, curl and IWR paths, Net→Curl fallback with curl
  resume, If-Range restart vs resume, VS generator mapping, error
  classification, fetch_deps SQLite end-to-end.
- Same suite with `-IncludeRealCdn` → **69 passed, 0 failed** (real CDN
  HEAD: 181,219,954 bytes, `Accept-Ranges: bytes`, ETag present).
- Full real-CDN end-to-end run of `fetch_cef.ps1`: 172.8 MB downloaded and
  verified (1013 entries), extracted, validated and installed in ~59 s.
- CMake configure parse-validated against the real CEF distribution
  (all target definitions and the new bootstrap custom command parse).

## What could NOT be tested here

This repair was developed and tested on a Linux sandbox (PowerShell 7.4).
The following can only be exercised on a real Windows machine and must be
confirmed by the first `START-HERE.bat` run:

- BITS transfer path (the BITS service and cmdlets exist only on Windows;
  the method is probed at runtime and skipped gracefully elsewhere).
- MSVC compilation of `main_win.cpp` / `odryss.rc` (VS 2026 toolchain) and
  the final link; CMake generate/build with generator
  `Visual Studio 18 2026`.
- Runtime launch of `odryss.exe` (bootstrap → `odryss.dll`), including the
  sandbox-enabled child-process flow (`MANUAL_TESTS.md` covers this).
- Registry-based SDK detection with real registry hives (vswhere/filesystem
  paths are covered by tests).


## v0.9.3 addendum — stage 3/5 failure (npm warning kills bootstrap)

Evidence (bootstrap.log.transcript, RAWRITZME, v0.9.2): stages 1 and 2 pass
(VS 2026 18.10.2, MSVC 14.51, CMake 4.5.1, CEF 172.8 MB fetched + verified
in 205 s), then step 3/5 dies with TerminatingError(node.exe) on
`npm warn deprecated tsc@2.0.4`.

Root cause chain:

1. `build_ui.ps1` line 7 ran `npx --yes tsc --version 2>$null` under
   `$ErrorActionPreference = "Stop"`. In Windows PowerShell 5.1, redirecting
   native stderr wraps each stderr line in an ErrorRecord; with EAP=Stop the
   first line becomes a terminating error. npm's harmless deprecation
   warning on stderr therefore killed the whole bootstrap.
2. `npx --yes tsc` also resolves the WRONG package — the deprecated `tsc`
   shim (v2.0.4, 2017), not the `typescript` compiler.
3. Hidden behind the first failure: `tsconfig.json` listed
   `ui/extensions/extensions.ts`, which never existed — the UI build would
   have failed with TS6053 next.

Fixes: scoped-EAP native invocation helper in `build_ui.ps1` (exit codes,
not stderr, decide success), `npx --yes -p typescript@5` (verified with
TypeScript 5.9.3), the extensions page created, and the same stderr trap
removed from `build.ps1` and `push-to-github.ps1`. `check_env.ps1` was
inspected and is already safe (EAP=Continue + per-check try/catch).

## v0.9.4 addendum — stage 4/5 configure failure (RAWRITZME, 2026-12-09)

v0.9.3 got through stages 1-3 on RAWRITZME (VS 2026 18.10.2 / MSVC 14.51.36231
/ CMake 4.5.1; CEF 158.0.7 downloaded via .NET streaming in 481s) and then
failed at step 4/5: `Configure failed` with **no CMake output in either log**.

### Root cause 1 — Windows SDK absent (primary)

Evidence from the transcript:

- `PS>TerminatingError(Get-ItemProperty)` for BOTH
  `HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots` and
  `HKLM:\SOFTWARE\WOW6432Node\Microsoft\Microsoft SDKs\Windows\v10.0`
  (missing keys — under EAP=Stop these become recorded terminating errors).
- The 3-source SDK probe returned nothing → `[warn] No Windows 10/11 SDK
  found - usually fine` (v0.9.3 text; wrong classification).
- Stage 4 failed ~5 s after start — consistent with CMake's compiler
  identification try-compile dying immediately (MSBuild cannot resolve
  `kernel32.lib` without the SDK), not with a real multi-minute configure.

VS 2026 can be installed with the MSVC compiler but without the Windows SDK;
the old stage-1 message ("usually fine; the C++ workload installs it") is
only true if the user did not uncheck it. Without the SDK no native Windows
build can link — hard requirement, not a warning.

### Root cause 2 — the real error was invisible (secondary, log bug)

`build.ps1` ran cmake as a bare native command. `Start-Transcript` records
PowerShell-stream output but native executables write directly to the console
device, so neither `bootstrap.log` nor `.transcript` captured cmake's stderr
with the actual error. The printed checklist was generic and even suggested
"Visual Studio 18 2026 not installed" while VS had just been detected.

### Fixes (v0.9.4)

1. `Get-OdryssWindowsSdkInfo` (module): every candidate SDK root+version is
   validated against the files the build actually needs —
   `Include\<v>\um`, `Include\<v>\ucrt`, `Lib\<v>\um\x64\kernel32.lib`.
   Registry probes use `Test-Path` + `-ErrorAction SilentlyContinue`, so a
   missing key (normal no-SDK case) never writes a transcript error record.
2. `bootstrap.ps1` stage 1/5 and `build.ps1` treat a missing SDK as a hard
   failure and print the exact VS Installer remediation
   (`Show-OdryssSdkRemediation`) BEFORE any download.
   Escape hatch: `ODRYSS_SKIP_SDK_CHECK=1`.
3. `build.ps1`: cmake invoked with explicit `-S <repo>`; configure/build
   output captured via `Invoke-OdryssCmakeStep` (live echo + full log file +
   80-line tail buffer), failure paths use `Show-OdryssCmakeFailure`
   (pattern diagnosis: sdk / generator / cmakecompat / sourcedir / lock /
   unknown) writing `build\cmake-configure.log` and `build\cmake-build.log`.
4. The `2>&1 | ForEach-Object` capture runs under a scoped
   `$ErrorActionPreference = "Continue"` — the PS 5.1 native-stderr trap
   (same class as the v0.9.3 npm bug) cannot kill the build script.

### Verification status (honest)

- Validated in the Linux sandbox with PowerShell 7.4.6: syntax parse of all
  changed scripts; fixture tests of `Get-OdryssWindowsSdkInfo` (valid /
  half-installed / multiple-version trees via a fake Windows Kits root);
  `Invoke-OdryssCmakeStep` against a stub cmake (success + failing + stderr
  paths) and the `Get-OdryssCmakeDiagnosis` patterns (MSB8036, kernel32.lib,
  generic unknown).
- NOT verifiable in the sandbox (no Windows): real MSVC/MSVC+SDK configure,
  the actual RAWRITZME rebuild, VS Installer component IDs. The stage-1 gate
  will re-verify the SDK on the real machine at the next run.

### v0.9.4 post-script: second configure-failure candidate found and closed

While packaging v0.9.4, a file-level diff against the shipped v0.9.3 zip
revealed the working tree had lost `src/extensions/extension_manager.cpp/.h`
and `ui/extensions/` (extensions.js/.ts/index.html) — files v0.9.3 shipped
and CMakeLists.txt still compiles. On ANY tree missing them, CMake configure
fails instantly with `Cannot find source file:
.../src/extensions/extension_manager.cpp` — the same few-second stage-4
signature. The RAWRITZME transcript cannot rule this variant out remotely
(the v0.9.3 zip itself contained the files, so it depends on how the folder
was extracted/copied). What is certain: RAWRITZME has no Windows SDK
(both SDK registry keys absent), so configure could not have succeeded
either way.

Actions taken:
1. The 5 files restored from the v0.9.3 zip; verified every
   `src/`/`tests/`/`resources/` path in CMakeLists.txt and every entry in
   tsconfig.json now exists in the tree.
2. `bootstrap.ps1` incomplete-tree guard extended to check
   `src\extensions\extension_manager.cpp` and `ui\extensions\index.html`
   and fail with a clear "extract the full zip into a fresh folder" message.
3. The v0.9.4 fix overlay zip re-includes the extensions files, so applying
   it onto a partially extracted v0.9.3 folder repairs that tree in place.
4. Packaging step for v0.9.4 now verifies the zip against the v0.9.3 file
   list (no source file may disappear between releases).

## v0.9.5 addendum — stage 1/5 "Windows SDK missing" after full reinstall (RAWRITZME, 2026-12-10)

Symptom (v0.9.4 transcript): step 1/5 detects Visual Studio 2026 (18.10.2),
MSVC 14.51.36231, CMake 4.5.1 and the `Visual Studio 18 2026` generator, then
fails in the same second with `[FAIL] No usable Windows 10/11 SDK found
(checked vswhere, registry and the Windows Kits filesystem)`.

Why v0.9.4 could not see a healthy SDK: it scanned exactly one filesystem
root (`C:\Program Files (x86)\Windows Kits\10`), checked `Windows Kits\
Installed Roots` only in the 64-bit registry view, and validated the
vswhere-reported SDK version only against the x86 root. Visual Studio 2026
is documented (Microsoft Developer Community issue #11052034) to write the
`KitsRoot10` registry value to the wrong one of the two Windows Kits folders
and/or install the SDK into `C:\Program Files\Windows Kits\10` — any of
which makes a single-root probe (and MSBuild itself) go blind.

v0.9.5 changes (all in `scripts\common\bootstrap-common.psm1` unless noted):

1. `Get-OdryssWindowsSdkInfo` probes BOTH Windows Kits roots from THREE
   sources (vswhere property, 4 registry keys across both views, direct
   filesystem scan) and validates every candidate tree
   (`Include\<v>\um`, `Include\<v>\ucrt`, `Lib\<v>\um\x64\kernel32.lib`).
2. New `ODRYSS_WINDOWS_KITS_DIR` override, checked first.
3. Every probe step is recorded; `Show-OdryssSdkProbeReport` prints the full
   trace to console and `build\bootstrap.log` on every SDK failure path.
4. New `Repair-OdryssKitsRoot` / `Invoke-OdryssKitsRootRepair`: when a
   validated SDK is found but `KitsRoot10` points elsewhere, the value is
   corrected in both registry views (Microsoft's own workaround); without
   admin rights the exact elevated `reg add` commands are printed.
5. `bootstrap.ps1`, `build.ps1`, `check_env.ps1` updated: ok-line shows the
   SDK root, failure path prints the trace, repair runs on every detection.
6. CMake diagnosis: any `C1083: Cannot open include file` (e.g. `ctype.h`,
   the KitsRoot10-bug signature) now maps to the SDK diagnosis + repair.

Verification: pwsh 7.4.6 parser clean on all four scripts; functional suite
`scripts/test_sdk_v095.ps1` 22/22 (override discovery, both-root scanning,
version preference, trace content, repair no-op, remediation text, ctype.h
diagnosis). Windows-side scan/registry/MSBuild behavior remains
machine-verified only — the probe trace exists precisely so the next failure
log, if any, is self-explanatory.
