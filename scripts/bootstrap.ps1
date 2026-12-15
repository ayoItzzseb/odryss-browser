# ODRYSS - one-click first-run bootstrap (launched by START-HERE.bat).
#
# Checks prerequisites with plain-language instructions, fetches CEF /
# SQLite / filter lists, builds the UI, compiles ODRYSS, runs the unit
# tests and offers to launch the browser.
#
# v0.9.2 bootstrap repair:
#   * accurate Visual Studio naming (vswhere: 18 = VS 2026, 17 = VS 2022)
#     instead of printing "Visual Studio 2022" for every installation;
#   * Windows SDK detection via vswhere + registry + filesystem (fixes the
#     false "SDK registry entry not found" warning);
#   * every stage logs start/completion and duration to build\bootstrap.log
#     and the real error text is surfaced instead of being swallowed;
#   * each downstream script's exit code is checked explicitly.
#
# v0.9.4 bootstrap repair (stage 4/5 configure failure on RAWRITZME):
#   * the Windows SDK is now a HARD prerequisite checked at stage 1/5, with
#     the exact VS Installer fix printed. v0.9.3 called a missing SDK
#     "usually fine" - it is not: without the SDK CMake configure fails
#     within seconds at compiler detection (kernel32.lib unresolvable),
#     and the user only found out AFTER the 10-minute CEF download;
#   * registry probes no longer leak "PS>TerminatingError" lines into the
#     transcript (missing keys are the NORMAL no-SDK case);
#   * build.ps1 now saves build\cmake-configure.log / build\cmake-build.log
#     and prints the real error + a targeted diagnosis on failure.
#
# Standalone usage (bypasses execution policy):
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\bootstrap.ps1
#
# A full log is written to build\bootstrap.log - send that file back if
# anything fails.
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",
    [switch]$NoLaunch,
    [switch]$NoPause
)

$ErrorActionPreference = "Stop"

$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking
Set-Location $repo
New-Item -ItemType Directory -Force -Path (Join-Path $repo "build") | Out-Null
$logPath = Join-Path $repo "build\bootstrap.log"
Set-Content -Path $logPath -Value ("ODRYSS bootstrap - {0} - PowerShell {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $PSVersionTable.PSVersion) -Encoding UTF8
try { Start-Transcript -Path "$logPath.transcript" -Force | Out-Null } catch { }

$script:Step = "startup"

function Fail([string]$message) {
    Write-Host ""
    Write-Host "==============================================================" -ForegroundColor Red
    Write-Host "  ODRYSS setup FAILED at step: $script:Step" -ForegroundColor Red
    Write-Host "  Reason: $message" -ForegroundColor Red
    Write-Host ""
    Write-Host "  Full log: $logPath (plus .transcript with every output line)" -ForegroundColor Yellow
    Write-Host "  Send those files back and it can be fixed from the real error." -ForegroundColor Yellow
    Write-Host "==============================================================" -ForegroundColor Red
    try { Stop-Transcript | Out-Null } catch { }
    if (-not $NoPause) { Read-Host "Press Enter to close" | Out-Null }
    exit 1
}

function Step([string]$name) {
    $script:Step = $name
    $script:StepStart = [System.Diagnostics.Stopwatch]::StartNew()
    Write-Host ""
    Write-Host "================================================================" -ForegroundColor Cyan
    Write-Host "  $name" -ForegroundColor Cyan
    Write-Host "================================================================" -ForegroundColor Cyan
    Add-Content -Path $logPath -Value ("[{0}] STAGE START: {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $name) -Encoding UTF8
}

function StepDone([string]$name) {
    $secs = 0
    if ($script:StepStart) { $secs = [int]$script:StepStart.Elapsed.TotalSeconds }
    Write-Host ("  [ok] $name (finished in {0:N0}s)" -f $secs) -ForegroundColor Green
    Add-Content -Path $logPath -Value ("[{0}] STAGE DONE: {1} ({2}s)" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $name, $secs) -Encoding UTF8
}

# ---------------------------------------------------------------------------
# Banner
# ---------------------------------------------------------------------------
Write-Host ""
Write-Host "  ODRYSS first-run setup" -ForegroundColor Cyan
Write-Host "  Repo:  $repo"
Write-Host "  Log:   $logPath"
Write-Host "  PowerShell: $($PSVersionTable.PSVersion)"
Write-Host ""

# Guard against incomplete trees (e.g. a partially published repository, a
# partial extraction, or an interrupted zip download). CMakeLists.txt compiles
# src/extensions/extension_manager.cpp and tsconfig builds
# ui/extensions/extensions.ts - if those files are missing, CMake configure
# fails instantly with "Cannot find source file", which is exactly the fast
# stage-4 failure mode this guard catches up front.
$markerFiles = @(
    "CMakeLists.txt",
    "src\app\main_win.cpp",
    "src\extensions\extension_manager.cpp",
    "ui\extensions\index.html",
    "ui\start\index.html"
)
$missing = @($markerFiles | Where-Object { -not (Test-Path (Join-Path $repo $_)) })
if ($missing.Count -gt 0) {
    Write-Host ""
    Write-Host "  This copy of the ODRYSS source tree is INCOMPLETE." -ForegroundColor Yellow
    Write-Host "  Missing file(s):" -ForegroundColor Yellow
    foreach ($m in $missing) {
        Write-Host "    - $m" -ForegroundColor Yellow
    }
    Write-Host ""
    Write-Host "  The build cannot work - CMake configure would fail with" -ForegroundColor Yellow
    Write-Host "  'Cannot find source file' for exactly these paths." -ForegroundColor Yellow
    Write-Host ""

    # Common cause: the zip was extracted a level too deep (Windows' "Extract
    # All" creates a folder named after the zip inside the current folder, or
    # the archive was opened instead of extracted). If exactly ONE sub-folder
    # here contains a complete tree, continue the setup from there.
    $completeNested = @()
    Get-ChildItem -LiteralPath $repo -Directory -ErrorAction SilentlyContinue |
    ForEach-Object {
        $inner = $_.FullName
        if (-not (Test-Path (Join-Path $inner "scripts\bootstrap.ps1"))) { return }
        $innerMissing = @($markerFiles | Where-Object { -not (Test-Path (Join-Path $inner $_)) })
        if ($innerMissing.Count -eq 0) { $completeNested += $inner }
    }
    if ($completeNested.Count -eq 1) {
        $nestedRepo = $completeNested[0]
        Write-Host "  Found a COMPLETE copy of the source tree at:" -ForegroundColor Green
        Write-Host "    $nestedRepo" -ForegroundColor Green
        Write-Host ""
        Write-Host "  Continuing setup from there automatically..." -ForegroundColor Green
        Write-Host ""
        try { Stop-Transcript | Out-Null } catch { }
        $nestedBootstrap = Join-Path $nestedRepo "scripts\bootstrap.ps1"
        & powershell -NoProfile -ExecutionPolicy Bypass -File $nestedBootstrap @PSBoundParameters
        exit $LASTEXITCODE
    } elseif ($completeNested.Count -gt 1) {
        Write-Host "  Complete copies were found in several sub-folders. Run START-HERE.bat" -ForegroundColor White
        Write-Host "  from one of these (and delete the extra copies):" -ForegroundColor White
        foreach ($n in $completeNested) {
            Write-Host "    - $n" -ForegroundColor White
        }
        Write-Host ""
    } else {
        Write-Host "  Fix: re-download the odryss-source zip (an interrupted download can" -ForegroundColor White
        Write-Host "  extract partially), right-click it > Extract All into a fresh folder" -ForegroundColor White
        Write-Host "  (do not copy sub-folders one by one), then run START-HERE.bat there." -ForegroundColor White
        Write-Host ""
    }
    Fail "Incomplete source tree (missing files listed above)."
}

if (-not ($env:PROCESSOR_ARCHITECTURE -eq "AMD64")) {
    Fail "This machine is not x64 Windows. ODRYSS builds on 64-bit Windows 10/11."
}

# ---------------------------------------------------------------------------
# Step 1: prerequisites
# ---------------------------------------------------------------------------
Step "1/5  Checking prerequisites"

# Visual Studio: vswhere-based, version-accurate (18 = VS 2026, 17 = VS 2022).
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = $null
if ($vswhere -and (Test-Path $vswhere)) {
    try {
        $vs = Get-OdryssVsInstance
    } catch { }
}
if (-not $vs) {
    Write-Host ""
    Write-Host "  Visual Studio with the C++ toolchain is not installed." -ForegroundColor Yellow
    Write-Host "  It is free. One-time setup:"
    Write-Host ""
    Write-Host "    1. Download 'Visual Studio 2022 Community' (or 2026):" -ForegroundColor White
    Write-Host "         https://visualstudio.microsoft.com/downloads/" -ForegroundColor White
    Write-Host "    2. Run the installer and tick the workload:" -ForegroundColor White
    Write-Host "         'Desktop development with C++'" -ForegroundColor White
    Write-Host "    3. Install (about 8 GB, can take a while)."
    Write-Host "    4. Run START-HERE.bat again."
    Write-Host ""
    Fail "Visual Studio C++ workload missing."
}
if ($vs.MajorVersion -lt 17) {
    Write-Host ""
    Write-Host "  Found $($vs.ProductName) $($vs.DisplayVersion) at $($vs.Path)." -ForegroundColor Yellow
    Write-Host "  ODRYSS needs Visual Studio 2022 (17) or Visual Studio 2026 (18)." -ForegroundColor Yellow
    Write-Host ""
    Fail "Unsupported Visual Studio version: $($vs.Version)"
}
Write-Host "  [ok] $($vs.ProductName) ($($vs.DisplayVersion)): $($vs.Path)"
$cl = $null
try { $cl = Test-OdryssClToolset -VsPath $vs.Path } catch { }
if ($cl) {
    Write-Host "  [ok] MSVC toolset: $cl"
} else {
    Write-Host "  [warn] MSVC x64 compiler (cl.exe) not found - the build will fail;" -ForegroundColor Yellow
    Write-Host "         open the VS Installer, Modify, tick the MSVC build tools." -ForegroundColor Yellow
}

# CMake (PATH first, then the copy bundled with VS).
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    try { [void](Add-OdryssVsCmakeToPath) } catch { }
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-Host ""
    Write-Host "  CMake was not found. Visual Studio normally bundles it." -ForegroundColor Yellow
    Write-Host "  Either:"
    Write-Host "    - reinstall VS with the 'Desktop development with C++' workload, or"
    Write-Host "    - install standalone CMake (add it to PATH during setup):"
    Write-Host "        https://cmake.org/download/"
    Write-Host ""
    Fail "CMake missing."
}
$cmakeVersion = ""
try { $cmakeVersion = Get-OdryssCmakeVersion } catch { }
Write-Host "  [ok] CMake: $cmakeVersion"
$generator = Get-OdryssVsGeneratorName $vs.MajorVersion
if ($generator) {
    Write-Host "  [ok] Build generator: $generator"
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue) -or
        -not (Test-OdryssCmakeGenerator -Generator $generator)) {
        Write-Host "  [warn] CMake $cmakeVersion does not know generator '$generator'." -ForegroundColor Yellow
        Write-Host "         VS 2026 needs CMake 4.2+ (VS-bundled CMake is fine)." -ForegroundColor Yellow
    }
}

# Windows SDK: vswhere + registry (both views) + BOTH Windows Kits
# filesystem locations, and the tree is VALIDATED (Include um/ucrt +
# Lib um/x64/kernel32.lib). Hard requirement: without it, CMake configure
# fails within seconds at compiler detection. v0.9.5 also repairs the
# KitsRoot10 registry value when Visual Studio 2026's known install bug
# pointed it at the wrong Windows Kits folder.
$sdk = $null
try { $sdk = Get-OdryssWindowsSdkInfo } catch { }
if ($sdk) {
    Write-Host "  [ok] Windows SDK: $($sdk.Version) (found via $($sdk.Source)) at $($sdk.Root)"
    try { Invoke-OdryssKitsRootRepair -ValidatedRoot $sdk.Root } catch { }
} elseif ($env:ODRYSS_SKIP_SDK_CHECK -eq "1") {
    Write-Host "  [warn] Windows SDK check skipped (ODRYSS_SKIP_SDK_CHECK=1) - the build" -ForegroundColor Yellow
    Write-Host "         will fail at configure if the SDK is really missing." -ForegroundColor Yellow
} else {
    Write-Host "  [FAIL] No usable Windows 10/11 SDK found (checked vswhere, the" -ForegroundColor Red
    Write-Host "         registry in both views and both Windows Kits locations)." -ForegroundColor Red
    Show-OdryssSdkProbeReport
    Show-OdryssSdkRemediation
    Fail "Windows SDK missing - native Windows builds cannot link without it (kernel32.lib etc.)."
}

if (Get-Command git -ErrorAction SilentlyContinue) { Write-Host "  [ok] Git" }
else { Write-Host "  [warn] Git not installed (optional; only needed for version control)" -ForegroundColor Yellow }

if (Get-Command python -ErrorAction SilentlyContinue) {
    Write-Host "  [ok] Python (used only to regenerate brand icons)"
} else {
    Write-Host "  [warn] Python not installed (optional - icon binaries are included" -ForegroundColor Yellow
    Write-Host "         in the repo; Python is only needed to regenerate them)" -ForegroundColor Yellow
}

if (Get-Command node -ErrorAction SilentlyContinue) { Write-Host "  [ok] Node.js (used only to rebuild the TypeScript UI)" }
else { Write-Host "  [warn] Node.js not installed (optional - compiled UI is included)" -ForegroundColor Yellow }

# Disk space: CEF + build tree needs roughly 6 GB.
try {
    $drive = (Get-PSDrive -Name $repo.Substring(0, 1) -ErrorAction SilentlyContinue)
    if ($drive -and $drive.Free -lt 6GB) {
        Write-Host ("  [warn] Only {0:N1} GB free on {1}: - 6+ GB recommended" -f ($drive.Free / 1GB), $repo.Substring(0, 1)) -ForegroundColor Yellow
    }
} catch { }

StepDone "Prerequisites checked"

# ---------------------------------------------------------------------------
# Step 2: CEF
# ---------------------------------------------------------------------------
Step "2/5  Fetching CEF (~181 MB download - be patient)"

try {
    & (Join-Path $PSScriptRoot "fetch_cef.ps1")
    if ($LASTEXITCODE -ne 0) { Fail "fetch_cef.ps1 exited with code $LASTEXITCODE - see the details above (they include the exact failure reason and recovery options)." }
    if (-not (Test-Path (Join-Path $repo "third_party\cef\cmake\FindCEF.cmake"))) {
        Fail "CEF still missing after fetch_cef.ps1 - see log above."
    }
} catch {
    Fail "CEF download/extract failed: $($_.Exception.Message)"
}
StepDone "CEF fetched and installed"

# ---------------------------------------------------------------------------
# Step 3: SQLite, filter lists, UI build
# ---------------------------------------------------------------------------
Step "3/5  Fetching SQLite + filter lists, building the UI"

try {
    & (Join-Path $PSScriptRoot "fetch_deps.ps1")
} catch {
    Fail "fetch_deps.ps1 failed: $($_.Exception.Message)"
}
if ($LASTEXITCODE -ne 0) { Fail "fetch_deps.ps1 exited with code $LASTEXITCODE - see the details above." }
if (-not (Test-Path (Join-Path $repo "third_party\sqlite\sqlite3.c"))) {
    Write-Host ""
    Write-Host "  SQLite amalgamation could not be downloaded automatically." -ForegroundColor Yellow
    Write-Host "  Manual fix:"
    Write-Host "    1. Open https://www.sqlite.org/download.html"
    Write-Host "    2. Download 'sqlite-amalgamation-<version>.zip' under 'Source Code'"
    Write-Host "    3. Extract sqlite3.c and sqlite3.h into  third_party\sqlite\"
    Write-Host ""
    Fail "SQLite amalgamation missing after fetch_deps.ps1."
}
$filters = (Get-ChildItem (Join-Path $repo "assets\filters\*.txt") -ErrorAction SilentlyContinue).Count
if ($filters -eq 0) {
    Write-Host "  [warn] Filter lists not downloaded - the browser still runs," -ForegroundColor Yellow
    Write-Host "         just without ad blocking. Can be fixed later." -ForegroundColor Yellow
} else {
    Write-Host "  [ok] Filter lists: $filters file(s)"
}
StepDone "Dependencies ready"

# ---------------------------------------------------------------------------
# Step 4: compile
# ---------------------------------------------------------------------------
Step "4/5  Compiling ODRYSS ($Config - first build takes 5-20 minutes)"

try {
    & (Join-Path $PSScriptRoot "build.ps1") -Config $Config
} catch {
    Fail "build.ps1 failed: $($_.Exception.Message)"
}
if ($LASTEXITCODE -ne 0) { Fail "build.ps1 exited with code $LASTEXITCODE - the exact CMake/compiler error is printed above and saved to build\cmake-configure.log / build\cmake-build.log. Send those files back." }

$binDir = Join-Path $repo "build\$Config"
if (-not (Test-Path (Join-Path $binDir "odryss.exe"))) {
    Fail "Build reported success but build\$Config\odryss.exe is missing."
}
StepDone "Compiled"

# ---------------------------------------------------------------------------
# Step 5: unit tests
# ---------------------------------------------------------------------------
Step "5/5  Running unit tests"

$testsExe = Join-Path $binDir "odryss_tests.exe"
if (Test-Path $testsExe) {
    & $testsExe
    if ($LASTEXITCODE -ne 0) {
        Fail "Unit tests failed (exit code $LASTEXITCODE). The build is broken - report this."
    }
} else {
    Write-Host "  [warn] odryss_tests.exe not found - skipping tests." -ForegroundColor Yellow
}
StepDone "Unit tests"

# ---------------------------------------------------------------------------
# Done
# ---------------------------------------------------------------------------
Write-Host ""
Write-Host "==============================================================" -ForegroundColor Green
Write-Host "  ODRYSS is built and ready." -ForegroundColor Green
Write-Host ""
Write-Host "  Browser:  $binDir\odryss.exe  (launches the client module odryss.dll)"
Write-Host "  Package:  powershell -File scripts\package.ps1 -Config $Config"
Write-Host "==============================================================" -ForegroundColor Green

try { Stop-Transcript | Out-Null } catch { }

if (-not $NoLaunch -and -not $env:ODRYSS_BOOTSTRAP_NO_LAUNCH) {
    $answer = Read-Host "Launch ODRYSS now? [Y/n]"
    if ($answer -notmatch "^[nN]") {
        Start-Process (Join-Path $binDir "odryss.exe") -WorkingDirectory $binDir
        Write-Host "ODRYSS launched."
    }
}
if (-not $NoPause) { Read-Host "Press Enter to close" | Out-Null }
