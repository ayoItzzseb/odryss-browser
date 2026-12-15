# ============================================================================
# ODRYSS - generates update-manifest.json for a release package.
#
# Called by .github/workflows/release.yml (and usable locally). The manifest
# is uploaded as a release asset next to the package zip; the in-browser
# updater downloads it and validates every field before using anything.
#
# Usage:
#   powershell -File scripts\make_update_manifest.ps1 `
#       -Version 1.0.1 -Tag v1.0.1 `
#       -RepoOwner ayoItzzseb -RepoName odryss-browser `
#       -ZipPath <path to odryss-windows-x64-v1.0.1.zip> `
#       -Channel stable [-Mandatory] [-NotesFile <file>] [-OutFile <path>]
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
    [string]$OutFile = ""
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $ZipPath)) {
    Write-Error "Package zip not found: $ZipPath"
}

# SHA-256 of the package (this is the only checksum source of truth; the
# updater additionally cross-checks checksums.txt).
$hash = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()

$notes = ""
if ($NotesFile -and (Test-Path -LiteralPath $NotesFile)) {
    $notes = (Get-Content -LiteralPath $NotesFile -Raw -ErrorAction SilentlyContinue)
    if ($notes) { $notes = $notes.Trim() }
}
if (-not $notes) { $notes = "ODRYSS $Version." }

$zipName = [System.IO.Path]::GetFileName($ZipPath)
$assetBase = "https://github.com/$RepoOwner/$RepoName/releases/download/$Tag"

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

Write-Host "Manifest written: $OutFile"
Write-Host "  version:    $Version ($Channel)"
Write-Host "  installer:  $assetBase/$zipName"
Write-Host "  sha256:     $hash"
