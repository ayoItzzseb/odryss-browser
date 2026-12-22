# ODRYSS troubleshooting

## First run on Windows (the classics)

| Symptom | Cause | Fix |
| --- | --- | --- |
| `File ...check_env.ps1 cannot be loaded because running scripts is disabled on this system` | Default Windows execution policy blocks all `.ps1` scripts | Double-click `START-HERE.bat` (it bypasses the policy), or prefix every command: `powershell -ExecutionPolicy Bypass -File scripts\check_env.ps1` |
| `'cmake' is not recognized as an internal or external command` | CMake not on PATH | Visual Studio bundles it under `...\<edition>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`; the build scripts auto-add it. Otherwise install CMake from https://cmake.org/download/ (tick "Add to PATH") |
| `No CMAKE_C_COMPILER could be found` / `MSVC ... not installed` | VS without the C++ workload | Open the Visual Studio Installer → Modify → tick **Desktop development with C++** |
| `Could not find any instance of Visual Studio` during configure on a VS 2026 machine | v0.9.1 hardcoded the VS 2022 generator | Fixed in v0.9.2: the generator is selected from the detected VS version (`Visual Studio 18 2026` for CMake ≥ 4.2). Update your scripts or install CMake 4.2+ |
| `No CMAKE_C_COMPILER could be found` / `MSB8036` / `LNK1104: cannot open file '...kernel32.lib'` / `C1083: Cannot open include file ('ctype.h'/'stdio.h'/...)` and configure fails within seconds | **Windows SDK missing or half-installed, or MSBuild is pointed at the wrong SDK folder** (VS 2026 has a known install bug writing `KitsRoot10` to the wrong Windows Kits folder) | Visual Studio Installer → Modify → tick **Desktop development with C++** and make sure a **Windows 11 SDK** entry is ticked in the right-hand Installation details panel. v0.9.4+ stops at stage 1/5 with these instructions before any download. v0.9.5+ scans BOTH `C:\Program Files (x86)\Windows Kits\10` and `C:\Program Files\Windows Kits\10`, both registry views, prints a full probe trace into the log on failure, and auto-repairs `KitsRoot10` (or prints the exact elevated `reg add` commands). SDK on a custom drive/folder: set `ODRYSS_WINDOWS_KITS_DIR` to that root. Escape hatch: set `ODRYSS_SKIP_SDK_CHECK=1` |
| CMake/compiler error missing from `bootstrap.log(.transcript)` | PS 5.1 `Start-Transcript` does not record native executable output (v0.9.3 and earlier) | Fixed in v0.9.4: `build.ps1` captures everything to `build\cmake-configure.log` / `build\cmake-build.log` and prints the error tail + diagnosis on failure |
| CEF download fails with `curl: (28) connection timed out` | Old versions used curl.exe as the only downloader; the Schannel curl build cannot connect on some networks | Fixed in v0.9.2: downloads go through BITS / .NET streaming first (curl is only a convenience fallback). Re-run `START-HERE.bat` or `scripts\fetch_cef.ps1` - interrupted downloads resume automatically |
| CEF download still fails (every method) | Firewall, antivirus or a corporate proxy blocks the CDN | Download the archive manually with any browser from the URL printed by the script, save it as `third_party\cache\cef_binary_<version>_windows64_minimal.tar.bz2`, then re-run the script - it validates and installs the saved file |
| `archive is corrupt or truncated` / `*.invalid-*` files appear in the cache | Download interrupted or corrupted in transit | Delete the quarantined `*.invalid-*` file(s) in `third_party\cache\` and re-run - partial downloads resume, complete ones are verified before use |
| `tar : The term 'tar' is not recognized` (old Windows 10) | bsdtar missing | Extract `third_party\cache\cef_binary_*.tar.bz2` manually with 7-Zip (twice: `.tar.bz2` → `.tar` → folder) into `third_party\cef\` |
| `RC : fatal error RC1015: cannot open input file 'assets/branding/odryss.ico'` | v0.9.0 zip did not include the generated icon binaries | Use a current zip (icons included), or `pip install pillow` then `python scripts\make_icons.py` |
| `Cannot find source file: src/extensions/extension_manager.cpp` | Incomplete copy of the source tree | Use the complete zip; `src/extensions/` and `ui/extensions/` must exist |
| Build fails with strange I/O errors | Repo inside a OneDrive/Dropbox-synced or very deep folder | Move the repo to a short local path like `C:\dev\odryss` and delete `build\` before rebuilding |
| `odryss_tests.exe` not found after build | Looked in the wrong directory | With the VS generator it is `build\Release\odryss_tests.exe` |
| `LNK1104: cannot open file '...\cef_sandbox.lib'` | v0.9.1 linked a library that CEF 158 no longer ships | Fixed in v0.9.2 (bootstrap sandbox model). Update your source tree |
| `odryss.exe` starts but immediately exits / runs without the sandbox | The launcher exe was started without `odryss.dll` next to it | Keep `odryss.exe` (CEF bootstrap) and `odryss.dll` (the browser client) in the same folder - the build and `scripts\package.ps1` arrange this |
| Setup finishes but ODRYSS shows no window | A shortcut can be missing on older installs, or startup may fail before the internal page has loaded | Check Start Menu → ODRYSS or run `%LOCALAPPDATA%\Programs\ODRYSS\odryss.exe` directly. New installers select the desktop shortcut by default. Check the log paths below; if `odryss.log` is absent, startup failed before logging initialized. Include the Windows version/build and any matching **Windows Logs → Application** error |

If `START-HERE.bat` fails: the window tells you the failing step and the log
file `build\bootstrap.log` contains everything. Send that log back — it has
the real error even when the console output scrolled away.

## Build

| Symptom | Cause | Fix |
| --- | --- | --- |
| `Must specify a CEF_ROOT value` | CEF not at `third_party\cef` | Run `scripts\fetch_cef.ps1` |
| `CEF not found` / `FindCEF.cmake` errors | Wrong arch or corrupt download | Re-run fetch script; verify `third_party\cef\README.txt` says windows64 |
| `The procedure entry point ... could not be located` / module errors on launch | `odryss.exe` (CEF bootstrap) and `odryss.dll` (the browser client) were separated | Keep both files in the same folder - the build and `scripts\package.ps1` arrange this |
| LNK2038: `_ITERATOR_DEBUG_LEVEL` mismatch | Mixing /MD Debug app with /MT CEF | Build Release (recommended) or ensure /MT Debug flags |
| `tsc: command not found` / npm errors | Node missing | Install Node.js or use committed .js output |
| Linker cannot find `libcef.dll` imports on Linux | Wrong CEF platform dir | Verify `third_party/cef/Release/libcef.so` exists |
| Tests fail to link sqlite | `third_party\sqlite\sqlite3.c` missing | Run `scripts\fetch_deps.ps1` |

## Runtime

| Symptom | Cause | Fix |
| --- | --- | --- |
| Window does not appear | GPU driver crash | Check `logs\cef.log`; try Settings > Performance > disable hardware acceleration (or `--disable-gpu` once to get to settings) |
| `Invalid file descriptor to ICU data` (Linux) | Resources not next to exe | Run from the directory containing `libcef.so`/`icudtl.dat` (runtime layout produced by `package.ps1`) |
| Blank internal pages (start/settings) | UI files missing next to exe | Re-run `scripts\package.ps1` or copy `ui\` next to the exe |
| `chrome://extensions` blank in Alloy windows | Chrome runtime page limitation | Use the ODRYSS extensions page; check `chrome://version` first |
| Extension did not load | Invalid manifest or path with spaces | Check `ui/extensions` error column; confirm folder contains `manifest.json` |
| Downloads missing pause/resume | CEF download completed before pause | Expected for fast downloads; resume applies only while in progress |
| High memory with many tabs | Expected: each tab is a renderer process | Enable tab sleeping (default on) and reduce sleep timeout |
| Session did not restore | Private window or disabled setting | Private sessions never persist; check Settings > Session |
| Blocked counter not moving | Filter lists missing | `scripts\fetch_filters.ps1`; verify `assets\filters\*.txt` next to the exe |

## Log files

| File | Content |
| --- | --- |
| `build\bootstrap.log` (+ `.transcript`) | First-run setup stages, timings, PowerShell-side errors |
| `build\cmake-configure.log` | Full CMake configure output (v0.9.4+) - the real "why did configure fail" file |
| `build\cmake-build.log` | Full CMake/MSBuild compile+link output (v0.9.4+) |
| `build\build.log` | build.ps1 [info]/[ok]/[warn]/[FAIL] lines |
| `%LOCALAPPDATA%\ODRYSS\logs\odryss.log` | ODRYSS lifecycle, timings, counters (no URLs) |
| `%LOCALAPPDATA%\ODRYSS\logs\cef.log` | Chromium internal warnings/errors (may contain URLs at DEBUG level; WARN by default) |

When reporting a launch bug: include the Windows version/build and the last 30
lines of `odryss.log` (or say if it does not exist), plus any matching Windows
Application event. If present, include the last 50 lines of `cef.log`. For
other bugs, include the ODRYSS version from the diagnostics page and the
reproduction steps.
Never attach full page URLs you consider private — the default logs already
avoid them.

## Resetting state

- Full reset: delete `%LOCALAPPDATA%\ODRYSS` (Windows) or
  `~/.local/share/odryss` (Linux). Bookmarks/history/settings are lost.
- Data-scoped reset: use Settings > Privacy > Clear browsing data, or the
  history page range buttons.
