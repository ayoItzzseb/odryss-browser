# ODRYSS - assembles a release package (exe + CEF runtime + UI + assets).
# Usage:  powershell -File scripts\package.ps1 [-Config Release] [-Out <dir>]
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",
    [string]$Out = "",
    [string]$Version = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$binDir = Join-Path $root "build\$Config"

if (-not (Test-Path "$binDir\odryss.exe")) {
    Write-Error "Build output missing at $binDir. Run scripts\build.ps1 first."
}

if (-not $Out) { $Out = Join-Path $root "dist\ODRYSS-$Config" }
New-Item -ItemType Directory -Force -Path $Out | Out-Null

Write-Host "Packaging into $Out ..."

# Executables + CEF runtime (already copied next to the exe by the build).
# On Windows the browser client is odryss.dll; odryss.exe is CEF's
# bootstrap launcher (copied by the build) that loads the DLL and keeps
# the Chromium sandbox enabled.
Copy-Item "$binDir\odryss.exe" $Out -Force
Copy-Item "$binDir\odryss.dll" $Out -Force -ErrorAction Stop
Copy-Item "$binDir\odryss_tests.exe" $Out -Force -ErrorAction SilentlyContinue

# CEF runtime binaries and resources (skip build-only leftovers).
$cefRuntime = @("libcef.dll", "libcef.lib", "chrome_elf.dll", "d3dcompiler_47.dll",
                "libEGL.dll", "libGLESv2.dll", "libvk_swiftshader.dll",
                "vk_swiftshader.dll", "vk_swiftshader_icd.json",
                "v8_context_snapshot.bin", "icudtl.dat",
                "chrome_100_percent.pak", "chrome_200_percent.pak",
                "resources.pak", "snapshot_blob.bin")
foreach ($f in $cefRuntime) {
    $src = Join-Path $binDir $f
    if (Test-Path $src) { Copy-Item $src $Out -Force }
}
$locales = Join-Path $binDir "locales"
if (Test-Path $locales) {
    Copy-Item $locales (Join-Path $Out "locales") -Recurse -Force
}

# UI + assets (already copied by the build, but keep them fresh).
Copy-Item (Join-Path $root "ui") (Join-Path $Out "ui") -Recurse -Force
Copy-Item (Join-Path $root "assets") (Join-Path $Out "assets") -Recurse -Force

# Refuse to produce a seemingly successful package that cannot start CEF or
# serve its initial internal page. Optional GPU/runtime helpers remain copied
# when present above, but these files are required for every Windows release.
$requiredRuntime = @("odryss.exe", "odryss.dll", "libcef.dll", "chrome_elf.dll",
                     "icudtl.dat", "resources.pak", "v8_context_snapshot.bin",
                     "chrome_100_percent.pak",
                     "chrome_200_percent.pak", "locales\en-US.pak",
                     "ui\chrome\index.html", "ui\chrome\chrome.css",
                     "ui\chrome\chrome.js", "ui\shared\bridge.js",
                     "ui\shared\tokens.css",
                     "ui\start\index.html")
foreach ($f in $requiredRuntime) {
    if (-not (Test-Path -LiteralPath (Join-Path $Out $f))) {
        throw "package is missing startup-critical file $f"
    }
}

# License documents.
Copy-Item (Join-Path $root "LICENSE") $Out -Force
Copy-Item (Join-Path $root "README.md") $Out -Force
Copy-Item (Join-Path $root "docs\BUILD.md") $Out -Force
Copy-Item (Join-Path $root "docs\TROUBLESHOOTING.md") $Out -Force
Copy-Item (Join-Path $root "docs\EXTENSIONS.md") $Out -Force
Copy-Item (Join-Path $root "docs\AUTO_UPDATER.md") $Out -Force -ErrorAction SilentlyContinue

# Update applier + version marker. The built-in updater spawns
# apply_update.ps1 (detached) to swap in a downloaded update after the
# browser exits - a package without it cannot self-update later.
Copy-Item (Join-Path $root "scripts\apply_update.ps1") $Out -Force
if (-not $Version) {
    $Version = "0.0.0"
    foreach ($line in (Get-Content (Join-Path $root "CMakeLists.txt"))) {
        if ($line -match 'ODRYSS_VERSION\s+"([0-9]+\.[0-9]+\.[0-9]+(?:-beta\.[0-9]+)?)"') {
            $Version = $matches[1]
        }
    }
}
if ($Version -notmatch '^\d+\.\d+\.\d+(-beta\.\d+)?$') {
    throw "Unsupported ODRYSS version '$Version' (expected X.Y.Z or X.Y.Z-beta.N)."
}
Set-Content -Path (Join-Path $Out "version.txt") -Value $Version -Encoding ASCII

# Visual C++ runtime DLLs when dynamically linked tooling requires them
# (CEF builds use /MT, so usually nothing extra is needed).
Write-Host ""
$size = (Get-ChildItem $Out -Recurse | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("Package ready: {0} ({1:N1} MB)" -f $Out, $size)
Write-Host "Run:  $Out\odryss.exe"
