# ============================================================================
# ODRYSS - build script (Debug/Release, x64).
# Usage:  powershell -File scripts\build.ps1 [-Config Release] [-Clean]
#
# v0.9.2 bootstrap repair:
#   * picks the CMake generator from the DETECTED Visual Studio version
#     (major 18 = "Visual Studio 18 2026", major 17 = "Visual Studio 17 2022")
#     instead of hardcoding VS 2022 - with Visual Studio 2026 installed the
#     hardcoded generator made configure fail with "no VS instance found";
#   * verifies the CMake actually knows that generator (VS 2026 needs 4.2+);
#   * re-configures automatically when build\ was generated with a different
#     generator (e.g. after switching VS versions);
#   * CEF 158 layout note: the Windows client builds as odryss.dll launched
#     via CEF's bootstrap.exe (copied to odryss.exe) - see CMakeLists.txt.
#
# v0.9.4 bootstrap repair (stage 4/5 configure failure on RAWRITZME):
#   * cmake is invoked with an explicit -S source directory (it previously
#     relied on the current working directory happening to be the repo root);
#   * cmake output is captured to build\cmake-configure.log and
#     build\cmake-build.log AND echoed live. Start-Transcript does not
#     record native executable output, so the old raw `cmake -B ...` call
#     left NO trace of the real error in either log - configure failed
#     silently in ~5 seconds and only the generic "most common causes"
#     checklist was printed;
#   * on failure the script prints the captured error tail plus a targeted
#     diagnosis (missing Windows SDK / generator / CMake 4 compat / locked
#     files) instead of a misleading generic checklist;
#   * the Windows SDK is checked up-front and is a hard requirement: with
#     MSVC present but no SDK, configure fails within seconds at compiler
#     detection (MSBuild cannot resolve kernel32.lib) - see
#     Show-OdryssSdkRemediation in scripts\common\bootstrap-common.psm1.
# ============================================================================
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",
    [string]$Version = "",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
if ($Version -and $Version -notmatch '^\d+\.\d+\.\d+(-beta\.\d+)?$') {
    throw "Unsupported ODRYSS version '$Version' (expected X.Y.Z or X.Y.Z-beta.N)."
}

$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$buildDir = Join-Path $repo "build"
Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking
Set-OdryssBootstrapLog (Join-Path (Join-Path $repo "build") "build.log")

# --- CMake resolution (PATH first, then the copy bundled with VS) -----------
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    [void](Add-OdryssVsCmakeToPath)
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-OdryssFail "CMake not found. Install 'Desktop development with C++' in Visual Studio or standalone CMake (https://cmake.org/download/), then retry. Or run START-HERE.bat which sets this up."
    exit 1
}
$cmakeVersion = Get-OdryssCmakeVersion
Write-OdryssInfo "CMake: $cmakeVersion"

# --- Visual Studio detection (vswhere, version-accurate) --------------------
$vs = Get-OdryssVsInstance
if (-not $vs) {
    Write-OdryssFail "No Visual Studio instance with the C++ x64 toolchain was found (vswhere). Install VS 2022/2026 Community with the 'Desktop development with C++' workload."
    exit 1
}
$cl = Test-OdryssClToolset -VsPath $vs.Path
Write-OdryssOk "$($vs.ProductName) $($vs.DisplayVersion) at $($vs.Path)$(if ($cl) { ' (MSVC ' + $cl + ')' })"

# Windows SDK - hard requirement (v0.9.4). With MSVC but no SDK, CMake's
# compiler detection fails within seconds because the try-compile cannot
# link kernel32.lib. Detect it BEFORE configure and give the exact fix.
# v0.9.5: BOTH Windows Kits locations are checked, and the KitsRoot10
# registry value is repaired when VS 2026's install bug pointed it
# elsewhere (otherwise MSBuild fails with "C1083: Cannot open include
# file" even though the SDK is installed).
$sdk = $null
try { $sdk = Get-OdryssWindowsSdkInfo } catch { }
if ($sdk) {
    Write-OdryssOk "Windows SDK: $($sdk.Version) (found via $($sdk.Source)) at $($sdk.Root)"
    try { Invoke-OdryssKitsRootRepair -ValidatedRoot $sdk.Root } catch { }
} elseif ($env:ODRYSS_SKIP_SDK_CHECK -eq "1") {
    Write-OdryssWarn "Windows SDK check skipped (ODRYSS_SKIP_SDK_CHECK=1) - configure may fail if the SDK is really missing."
} else {
    Write-OdryssFail "No usable Windows 10/11 SDK found (checked vswhere, the registry in both views and both Windows Kits locations)."
    Show-OdryssSdkProbeReport
    Show-OdryssSdkRemediation
    exit 1
}

$generator = Get-OdryssVsGeneratorName $vs.MajorVersion
if (-not $generator) {
    Write-OdryssFail "$($vs.ProductName) is not supported. ODRYSS builds with Visual Studio 2022 (17) or Visual Studio 2026 (18)."
    exit 1
}
if (-not (Test-OdryssCmakeGenerator -Generator $generator)) {
    Write-OdryssFail "CMake $cmakeVersion does not support generator '$generator' (Visual Studio 2026 needs CMake 4.2+). Fix: use the CMake bundled with Visual Studio (the scripts auto-add it to PATH) or install CMake 4.2+ from https://cmake.org/download/"
    exit 1
}
Write-OdryssInfo "CMake generator: $generator"

# --- Dependency checks -------------------------------------------------------
if (-not (Test-Path (Join-Path (Join-Path $repo "third_party") "cef/cmake/FindCEF.cmake"))) {
    Write-OdryssFail "CEF is missing. Run scripts\fetch_cef.ps1 first (or START-HERE.bat)."
    exit 1
}
if (-not (Test-Path (Join-Path (Join-Path $repo "third_party") "sqlite/sqlite3.c"))) {
    Write-OdryssFail "SQLite is missing. Run scripts\fetch_deps.ps1 first (or START-HERE.bat)."
    exit 1
}

# --- Branding binaries (committed; restore from base64 copy if needed) ------
if (-not (Test-Path (Join-Path $repo "assets\branding\odryss.ico"))) {
    $b64 = Join-Path $repo "assets\branding\odryss.ico.b64"
    if (Test-Path $b64) {
        Write-OdryssInfo "Restoring brand icon from committed base64 copy..."
        certutil -decode "$b64" (Join-Path $repo "assets\branding\odryss.ico") | Out-Null
    }
}
if (-not (Test-Path (Join-Path $repo "assets\branding\odryss.ico"))) {
    Write-OdryssInfo "Generating brand assets (requires Python + Pillow)..."
    if (-not (Get-Command python -ErrorAction SilentlyContinue)) {
        Write-Host ""
        Write-Host "  odryss.ico is missing and Python is not installed. One-time fix:" -ForegroundColor Yellow
        Write-Host "    1. Install Python from https://www.python.org/downloads/ (tick 'Add to PATH')"
        Write-Host "    2. pip install pillow"
        Write-Host "    3. python scripts\make_icons.py"
        Write-Host ""
        Write-OdryssFail "odryss.ico missing and Python unavailable - see the fix printed above."
        exit 1
    }
    # PS 5.1: a redirected native stderr line (the PIL traceback) becomes a
    # terminating error under $ErrorActionPreference=Stop - scope it to
    # Continue and judge by $LASTEXITCODE instead.
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try { & python -c "import PIL" 2>$null | Out-Null } finally { $ErrorActionPreference = $prevEap }
    if ($LASTEXITCODE -ne 0) {
        Write-OdryssInfo "Installing Pillow (one-time)..."
        python -m pip install --quiet pillow
        if ($LASTEXITCODE -ne 0) {
            Write-OdryssFail "Could not install Pillow. Run manually: pip install pillow"
            exit 1
        }
    }
    python (Join-Path $repo "scripts\make_icons.py")
    if ($LASTEXITCODE -ne 0) {
        Write-OdryssFail "Icon generation failed. Install Pillow: pip install pillow"
        exit 1
    }
}
if (-not (Test-Path (Join-Path $repo "assets\branding\odryss.ico"))) {
    Write-OdryssFail "odryss.ico is still missing after restoration - report this."
    exit 1
}

# --- Configure (generator-aware; reconfigure when the generator changed) ----
if (Test-Path (Join-Path $buildDir "CMakeCache.txt")) {
    $cachedGen = ""
    foreach ($line in (Get-Content (Join-Path $buildDir "CMakeCache.txt") -ErrorAction SilentlyContinue)) {
        if ($line -match "^CMAKE_GENERATOR(:[^=]*)?=(.*)$") { $cachedGen = $matches[2].Trim() }
    }
    if ($cachedGen -and $cachedGen -ne $generator) {
        Write-OdryssWarn "build\ was configured with generator '$cachedGen' but this machine uses '$generator' - removing the cache to re-configure."
        try {
            Remove-Item (Join-Path $buildDir "CMakeCache.txt") -Force -ErrorAction Stop
            Remove-Item (Join-Path $buildDir "CMakeFiles") -Recurse -Force -ErrorAction SilentlyContinue
        } catch {
            Write-OdryssFail "Could not reset the stale build cache ($($_.Exception.Message)). Close editors/build windows and delete build\ manually, then retry."
            exit 1
        }
    }
}

if (-not (Test-Path (Join-Path $buildDir "CMakeCache.txt"))) {
    Write-OdryssInfo "Configuring ($Config, x64, generator: $generator) - full output goes to build\cmake-configure.log"
    $cmakeArgs = @(
        "-S", $repo, "-B", $buildDir, "-G", $generator, "-A", "x64",
        "-DODRYSS_ENABLE_SANDBOX=ON"
    )
    if ($Version) { $cmakeArgs += "-DODRYSS_VERSION=$Version" }
    $r = Invoke-OdryssCmakeStep -LogPath (Join-Path $buildDir "cmake-configure.log") -CmakeArgs $cmakeArgs
    if ($r.Exit -ne 0) {
        Show-OdryssCmakeFailure -Title "Configure failed (cmake exit $($r.Exit))" -Result $r
        exit 1
    }
    Write-OdryssOk "Configure done."
} elseif ($Version) {
    # Release builds may reuse a cached tree; still force its embedded updater
    # version to agree with the tag before compiling.
    $r = Invoke-OdryssCmakeStep -LogPath (Join-Path $buildDir "cmake-configure.log") -CmakeArgs @(
        "-S", $repo, "-B", $buildDir, "-DODRYSS_VERSION=$Version"
    )
    if ($r.Exit -ne 0) {
        Show-OdryssCmakeFailure -Title "Version reconfigure failed (cmake exit $($r.Exit))" -Result $r
        exit 1
    }
}

# --- Compile -----------------------------------------------------------------
Write-OdryssInfo "Compiling ($Config) - full output goes to build\cmake-build.log"
if ($Clean) {
    $r = Invoke-OdryssCmakeStep -LogPath (Join-Path $buildDir "cmake-build.log") -CmakeArgs @(
        "--build", $buildDir, "--config", $Config, "--clean-first"
    )
} else {
    $r = Invoke-OdryssCmakeStep -LogPath (Join-Path $buildDir "cmake-build.log") -CmakeArgs @(
        "--build", $buildDir, "--config", $Config
    )
}
if ($r.Exit -ne 0) {
    Show-OdryssCmakeFailure -Title "Build failed (cmake exit $($r.Exit))" -Result $r
    exit 1
}

$exePath = Join-Path $buildDir "$Config\odryss.exe"
$dllPath = Join-Path $buildDir "$Config\odryss.dll"
if (-not (Test-Path $exePath)) {
    Write-OdryssFail "Build reported success but $exePath is missing."
    exit 1
}
if (-not (Test-Path $dllPath)) {
    Write-OdryssWarn "odryss.dll missing - the launcher exe (bootstrap) needs it next to itself. Re-run the build."
}

Write-Host ""
Write-OdryssOk "Build complete."
Write-Host "  Launcher: build\$Config\odryss.exe  (CEF bootstrap - loads odryss.dll, sandbox enabled)"
Write-Host "  Module:   build\$Config\odryss.dll   (the browser client)"
Write-Host "  Tests:    build\$Config\odryss_tests.exe"
Write-Host "  Package:  scripts\package.ps1 -Config $Config"
