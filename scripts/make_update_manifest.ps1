# ============================================================================
# ODRYSS - generates and SIGNS update-manifest.json for a release package.
#
# Called by .github/workflows/release.yml (and usable locally). The manifest
# is uploaded as a release asset next to the package zip; the in-browser
# updater downloads it, verifies the detached Ed25519 signature against the
# public key compiled into the browser, and only then validates the fields:
#
#   update-manifest.json      the manifest (canonical bytes that get signed)
#   update-manifest.json.sig  detached signature over those exact bytes
#
# Usage:
#   powershell -File scripts\make_update_manifest.ps1 `
#       -Version 1.0.1 -Tag v1.0.1 `
#       -RepoOwner ayoItzzseb -RepoName odryss-browser `
#       -ZipPath <path to odryss-windows-x64-v1.0.1.zip> `
#       -SignKeyFile <path to odryss-update-signing.key> `
#       -Channel stable [-Mandatory] [-NotesFile <file>] [-OutFile <path>]
#
# The signing key can also come from the ODRYSS_SIGNING_KEY_FILE environment
# variable. Signing is mandatory: an unsigned manifest is never accepted by
# the updater, so this script refuses to produce one.
# ============================================================================
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$Tag,
    [Parameter(Mandatory = $true)][string]$RepoOwner,
    [Parameter(Mandatory = $true)][string]$RepoName,
    [Parameter(Mandatory = $true)][string]$ZipPath,
    [ValidateSet("stable", "beta")]
    [string]$Channel = "stable",
    [switch]$Mandatory,
    [string]$NotesFile = "",
    [string]$MinimumUpdaterVersion = "0.9.4",
    [string]$OutFile = "",
    [string]$SignKeyFile = "",
    [string]$SignerExe = "",
    # Base URL the assets will be downloadable from. Defaults to this
    # repository's GitHub release downloads; scripts\test-updater.ps1 passes
    # its loopback server URL instead.
    [string]$AssetBaseUrl = ""
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $ZipPath)) {
    Write-Error "Package zip not found: $ZipPath"
}

if (-not $SignKeyFile) { $SignKeyFile = $env:ODRYSS_SIGNING_KEY_FILE }
if (-not $SignKeyFile -or -not (Test-Path -LiteralPath $SignKeyFile)) {
    Write-Error ("Signing key not found. Pass -SignKeyFile <path> or set ODRYSS_SIGNING_KEY_FILE. " +
                 "Create one with:  odryss_sign keygen <secret.key> <public.key>  " +
                 "(unsigned manifests are rejected by the updater).")
}

# Locate the signer built with the project (build\tools\<Config>\odryss_sign.exe
# for Visual Studio generators, build\tools\odryss_sign.exe for single-config).
if (-not $SignerExe) {
    $root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
    $candidates = @(
        (Join-Path $root "build\tools\Release\odryss_sign.exe"),
        (Join-Path $root "build\tools\odryss_sign.exe"),
        (Join-Path $root "build\Release\odryss_sign.exe")
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c) { $SignerExe = $c; break }
    }
}
if (-not $SignerExe -or -not (Test-Path -LiteralPath $SignerExe)) {
    Write-Error "odryss_sign.exe not found - run scripts\build.ps1 first (it is built as part of the project)."
}

# SHA-256 of the package (this is the only checksum source of truth; the
# updater additionally cross-checks checksums.txt).
$hash = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()

$notes = ""
if ($NotesFile -and (Test-Path -LiteralPath $NotesFile)) {
    $notes = (Get-Content -LiteralPath $NotesFile -Raw -Encoding UTF8 -ErrorAction SilentlyContinue)
    if ($notes) { $notes = $notes.Trim() }
}
if (-not $notes) { $notes = "ODRYSS $Version." }

$zipName = [System.IO.Path]::GetFileName($ZipPath)
$assetBase = if ($AssetBaseUrl) { $AssetBaseUrl.TrimEnd('/') } else { "https://github.com/$RepoOwner/$RepoName/releases/download/$Tag" }

# publishedAt: current UTC in ISO 8601 (the manifest describes the release
# being created; GitHub's own published_at may differ by seconds, which is
# fine - the field is informational for the UI).
$published = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")

$manifest = [ordered]@{
    product               = "ODRYSS"
    version               = $Version
    channel               = $Channel
    platform              = "windows-x64"
    minimumUpdaterVersion = $MinimumUpdaterVersion
    releaseNotes          = $notes
    publishedAt           = $published
    installerUrl          = "$assetBase/$zipName"
    installerSha256       = $hash
    mandatory             = [bool]$Mandatory
}

$json = $manifest | ConvertTo-Json -Depth 3
if (-not $OutFile) { $OutFile = Join-Path ([System.IO.Path]::GetDirectoryName($ZipPath)) "update-manifest.json" }
# UTF-8 without BOM: the C++ JSON parser handles BOMs, but keep the asset clean.
[System.IO.File]::WriteAllText($OutFile, $json + [Environment]::NewLine,
    (New-Object System.Text.UTF8Encoding($false)))

# Detached Ed25519 signature over the exact manifest bytes written above.
$sigFile = "$OutFile.sig"
$prev = $ErrorActionPreference
$ErrorActionPreference = "Continue"
$signOutput = & $SignerExe sign $SignKeyFile $OutFile $sigFile 2>&1
$signExit = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($signExit -ne 0 -or -not (Test-Path -LiteralPath $sigFile)) {
    Write-Error ("Manifest signing failed (odryss_sign exit $signExit): " + ($signOutput | Out-String))
}

Write-Host "Manifest written and signed: $OutFile"
Write-Host "  signature:  $sigFile"
Write-Host "  version:    $Version ($Channel)"
Write-Host "  installer:  $assetBase/$zipName"
Write-Host "  sha256:     $hash"
Write-Host "Upload BOTH update-manifest.json and update-manifest.json.sig to the release."
