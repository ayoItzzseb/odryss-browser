# ============================================================================
# ODRYSS - development environment checker (Windows build machine).
# Usage:  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check_env.ps1
#
# v0.9.2 bootstrap repair:
#   * Visual Studio detection is vswhere-based and version-accurate:
#       major 18 = Visual Studio 2026 (supported, CMake >= 4.2 generator)
#       major 17 = Visual Studio 2022 (supported)
#       older    = reported as unsupported with exact fix instructions
#     (the previous version printed "Visual Studio 2022" for any install,
#      including v18 folders.)
#   * Windows SDK detection uses three sources (vswhere, registry, Windows
#     Kits filesystem) - the old single-registry-value check produced false
#     "SDK missing" warnings on healthy machines.
#   * verifies the actual C++ toolset (cl.exe for Hostx64/x64), MSBuild and
#     the CMake generator the build will use.
#
# REQUIRED items block the build. OPTIONAL items only affect regeneration
# of UI output / brand assets, both of which are committed to the repo.
# ============================================================================
param(
    [string]$CefRoot = ""
)

$ErrorActionPreference = "Continue"

if (-not $CefRoot) {
    $CefRoot = Join-Path (Join-Path $PSScriptRoot "..") "third_party/cef"
}
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking

Write-Host ""
Write-Host "ODRYSS environment check" -ForegroundColor Cyan
Write-Host "========================"

$failures = @()

function Check([string]$name, [scriptblock]$fn, [string]$fix, [switch]$Optional) {
    try {
        $result = & $fn
        if ($result) {
            Write-Host "[OK]   $name $result"
        } else {
            if ($Optional) {
                Write-Host "[warn] $name (optional)" -ForegroundColor Yellow
                if ($fix) { Write-Host "         $fix" -ForegroundColor DarkGray }
            } else {
                Write-Host "[FAIL] $name" -ForegroundColor Red
                if ($fix) { Write-Host "         $fix" -ForegroundColor Yellow }
                $script:failures += $name
            }
        }
    } catch {
        Write-Host "[FAIL] $name ($($_.Exception.Message))" -ForegroundColor Red
        if (-not $Optional) { $script:failures += $name }
    }
}

# --- REQUIRED --------------------------------------------------------------
$script:vsInstance = $null

Check "Windows x64" {
    $v = [System.Environment]::OSVersion.Version
    if ($v.Major -ge 10 -and [System.Environment]::Is64BitOperatingSystem) {
        return "$($v.Major).$($v.Minor) build $($v.Build)"
    }
    return $null
} "Windows 10/11 64-bit required."

Check "Visual Studio (C++ x64 toolchain)" {
    $vs = Get-OdryssVsInstance
    if (-not $vs) { return $null }
    if ($vs.MajorVersion -lt 17) {
        Write-Host ""
        Write-Host "         Found $($vs.ProductName) $($vs.DisplayVersion) at $($vs.Path)" -ForegroundColor Yellow
        Write-Host "         ODRYSS needs Visual Studio 2022 (17) or Visual Studio 2026 (18)." -ForegroundColor Yellow
        return $null
    }
    $cl = Test-OdryssClToolset -VsPath $vs.Path
    if (-not $cl) {
        Write-Host ""
        Write-Host "         $($vs.ProductName) found at $($vs.Path) but the MSVC x64 compiler" -ForegroundColor Yellow
        Write-Host "         (cl.exe for Hostx64/x64) is missing - open the VS Installer," -ForegroundColor Yellow
        Write-Host "         Modify, and make sure the MSVC v14x build tools are ticked." -ForegroundColor Yellow
        return $null
    }
    $script:vsInstance = $vs
    return "$($vs.ProductName) $($vs.DisplayVersion) at $($vs.Path) (MSVC $cl)"
} "Install the free 'Visual Studio 2022 Community' or 'Visual Studio 2026 Community' and tick the workload 'Desktop development with C++'. https://visualstudio.microsoft.com/downloads/"

Check "CMake" {
    if (Get-Command cmake -ErrorAction SilentlyContinue) {
        $v = Get-OdryssCmakeVersion
        return $v
    }
    if (Add-OdryssVsCmakeToPath) {
        return "(found in Visual Studio; added to PATH for this session) $(Get-OdryssCmakeVersion)"
    }
    return $null
} "Visual Studio bundles CMake; reinstall VS with the C++ workload, or install standalone CMake from https://cmake.org/download/ (tick 'Add to PATH')."

Check "CMake generator for this Visual Studio" {
    if (-not $script:vsInstance) { return $null }
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { return $null }
    $gen = Get-OdryssVsGeneratorName $script:vsInstance.MajorVersion
    if (-not $gen) { return $null }
    if (-not (Test-OdryssCmakeGenerator -Generator $gen)) {
        Write-Host ""
        Write-Host "         CMake $(Get-OdryssCmakeVersion) does not know generator '$gen'." -ForegroundColor Yellow
        Write-Host "         Visual Studio 2026 needs CMake 4.2+ (standalone or VS-bundled)." -ForegroundColor Yellow
        return $null
    }
    return "will use '$gen'"
} "Fix: use the CMake bundled with Visual Studio (auto-detected by the build scripts) or install CMake 4.2+."

Check "Windows SDK 10/11" {
    $sdk = Get-OdryssWindowsSdkInfo
    if ($sdk) {
        return "$($sdk.Version) at $($sdk.Root) (found via $($sdk.Source))"
    }
    Show-OdryssSdkProbeReport
    Show-OdryssSdkRemediation
    return $null
} "REQUIRED - without the SDK the build cannot link kernel32.lib and CMake configure fails within seconds. Fix: Visual Studio Installer -> Modify -> tick 'Desktop development with C++' and make sure a 'Windows 11 SDK' entry is ticked in the right-hand Installation details panel. (SDK on a custom drive/folder: set ODRYSS_WINDOWS_KITS_DIR to that Windows Kits root; escape hatch: ODRYSS_SKIP_SDK_CHECK=1.)"

Check "CEF distribution" {
    $check = Test-OdryssCefDirectory -CefDir $CefRoot
    if ($check -and $check.Valid) {
        $label = "present"
        if ($check.Version) { $label = $check.Version }
        if ($check.Platform) { $label += " ($($check.Platform))" }
        return $label
    }
    return $null
} "Run:  powershell -ExecutionPolicy Bypass -File scripts\fetch_cef.ps1   (~181 MB download)"

Check "SQLite amalgamation" {
    if (Test-Path (Join-Path (Join-Path $repoRoot "third_party") "sqlite/sqlite3.c")) { return "present" }
    return $null
} "Run:  powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1"

# --- OPTIONAL ---------------------------------------------------------------

Check "Git" {
    $v = git --version 2>$null
    if ($v) { return $v }
    return $null
} "Optional. https://git-scm.com/download/win" -Optional

Check "Python 3 (brand icon regeneration)" {
    $v = python --version 2>$null
    if ($v) { return $v }
    return $null
} "Optional - icon binaries are committed. To regenerate: python + 'pip install pillow'." -Optional

Check "Node.js (TypeScript UI rebuild)" {
    $v = node --version 2>$null
    if ($v) { return $v }
    return $null
} "Optional - compiled .js is committed. To rebuild UI: https://nodejs.org" -Optional

# Disk space: CEF + build tree needs roughly 6 GB.
try {
    $drive = (Get-PSDrive -Name $repoRoot.Substring(0, 1) -ErrorAction SilentlyContinue)
    if ($drive -and $drive.Free -lt 6GB) {
        Write-Host ("[warn] Only {0:N1} GB free on {1}: - 6+ GB recommended" -f ($drive.Free / 1GB), $repoRoot.Substring(0, 1)) -ForegroundColor Yellow
    }
} catch { }

Write-Host ""
if ($failures.Count -eq 0) {
    Write-Host "Everything required is present. Build with:" -ForegroundColor Green
    Write-Host "  powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Release"
    Write-Host "or simply double-click START-HERE.bat (it does everything)."
    exit 0
} else {
    Write-Host ("Missing required components: {0}" -f ($failures -join ", ")) -ForegroundColor Red
    Write-Host "Fix the [FAIL] items above (instructions printed next to each), or just run START-HERE.bat."
    exit 1
}
