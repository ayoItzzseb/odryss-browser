# ============================================================================
# ODRYSS - fetches the SQLite amalgamation (public domain) and hands off to
# the filter-list downloader and the UI build.
#
# v0.9.2 bootstrap repair:
#   * the SQLite zip goes through the shared resilient downloader
#     (BITS / .NET streaming / curl / IWR - retries, resume, validation)
#   * the zip is validated (PK zip magic + size) and extracted to a staging
#     directory first; the previous third_party\sqlite is only replaced
#     after the new files are verified, with automatic backup/restore
#   * download failures print actionable manual instructions
#
# Optional parameters (used by the automated tests, safe to ignore):
#   -RepoRoot         operate on a different tree than the repository root
#   -DownloadPageUrl  override the sqlite.org download page
#   -AmalgamationUrl  override the zip URL (skips the page scrape)
#   -SkipFilters      do not call fetch_filters.ps1
#   -SkipUi           do not call build_ui.ps1
# ============================================================================
param(
    [string]$RepoRoot = "",
    [string]$DownloadPageUrl = "https://www.sqlite.org/download.html",
    [string]$AmalgamationUrl = "",
    [switch]$SkipFilters,
    [switch]$SkipUi
)

$ErrorActionPreference = "Stop"

if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path }
$repo = $RepoRoot
Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking
Set-OdryssBootstrapLog (Join-Path (Join-Path $repo "build") "fetch_deps.log")

$thirdParty = Join-Path $repo "third_party"
$cacheDir = Join-Path $thirdParty "cache"
$sqliteDir = Join-Path $thirdParty "sqlite"

# ---------------------------------------------------------------------------
# SQLite amalgamation
# ---------------------------------------------------------------------------
if (Test-Path (Join-Path $sqliteDir "sqlite3.c")) {
    Write-OdryssOk "SQLite already present at $sqliteDir"
} else {
    try {
        New-Item -ItemType Directory -Force -Path $cacheDir | Out-Null

        $zipUrl = $AmalgamationUrl
        if (-not $zipUrl) {
            Write-OdryssInfo "looking up the current SQLite amalgamation version..."
            $page = $null
            for ($attempt = 1; $attempt -le 3; $attempt++) {
                try {
                    $page = Invoke-WebRequest -Uri $DownloadPageUrl -UseBasicParsing -TimeoutSec 30
                    break
                } catch {
                    if ($attempt -lt 3) {
                        Write-OdryssWarn "download page fetch attempt $attempt failed: $(Get-OdryssFailureDescription $_.Exception) - retrying"
                        Start-Sleep -Seconds 3
                    } else { throw }
                }
            }
            if ($page.Content -match "(\d{4})/(sqlite-amalgamation-(\d+)\.zip)") {
                $year = $matches[1]
                $zipName = $matches[2]
                $ver = $matches[3]
                $pageBase = ""
                if ($DownloadPageUrl -match "^(https?://[^/]+)") { $pageBase = $matches[1] }
                $zipUrl = "$pageBase/$year/$zipName"
            } else {
                throw "could not parse the SQLite download page layout"
            }
        }

        $zipNameOnly = [System.IO.Path]::GetFileName($zipUrl)
        $zipPath = Join-Path $cacheDir $zipNameOnly

        $info = Get-OdryssHttpFileInfo -Url $zipUrl -ConnectTimeoutSec 30
        $serverSize = 0
        if ($info) { $serverSize = $info.Length }

        if ((Test-Path -LiteralPath $zipPath) -and ($serverSize -le 0 -or (Get-Item -LiteralPath $zipPath).Length -eq $serverSize)) {
            Write-OdryssOk "reusing the cached SQLite zip: $zipPath"
        } else {
            Write-OdryssInfo "downloading $zipUrl ..."
            $dl = Invoke-OdryssDownload -Url $zipUrl -OutFile $zipPath `
                -Methods @("Net", "Iwr", "Curl") -ServerSize $serverSize
            Write-OdryssOk ("SQLite zip downloaded via '{0}' ({1:N1} KB)" -f $dl.Method, ($dl.Bytes / 1KB))
        }

        # Validate: zip magic + size, then a staging extraction.
        if ((Test-OdryssBzip2Magic -Path $zipPath)) {
            throw "downloaded file is a bzip2 archive, not a zip - wrong URL?"
        }
        $magic = $false
        try {
            $fs = [System.IO.File]::OpenRead($zipPath)
            try {
                $b = New-Object byte[] 2
                if ($fs.Read($b, 0, 2) -eq 2 -and $b[0] -eq 0x50 -and $b[1] -eq 0x4B) { $magic = $true }
            } finally { $fs.Close() }
        } catch { }
        if (-not $magic) { throw "downloaded SQLite file is not a valid zip archive (missing PK magic)" }

        $staging = Join-Path $thirdParty (".sqlite-stage-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
        New-Item -ItemType Directory -Force -Path $staging | Out-Null
        try {
            Expand-Archive -Path $zipPath -DestinationPath $staging -Force
            $cFile = Get-ChildItem $staging -Recurse -Filter "sqlite3.c" | Select-Object -First 1
            $hFile = Get-ChildItem $staging -Recurse -Filter "sqlite3.h" | Select-Object -First 1
            if (-not $cFile -or -not $hFile) {
                throw "zip does not contain sqlite3.c / sqlite3.h"
            }
            $newDir = $cFile.Directory.FullName

            # Install with backup/restore.
            $backup = $null
            if (Test-Path -LiteralPath $sqliteDir) {
                $backup = "$sqliteDir.old-" + (Get-Date -Format "yyyyMMdd-HHmmss")
                Move-Item -LiteralPath $sqliteDir -Destination $backup -Force
            }
            try {
                Move-Item -LiteralPath $newDir -Destination $sqliteDir -Force
            } catch {
                if ($backup) { try { Move-Item -LiteralPath $backup -Destination $sqliteDir -Force } catch { } }
                throw "could not move the extracted SQLite files into place: $($_.Exception.Message)"
            }
            if (-not (Test-Path (Join-Path $sqliteDir "sqlite3.c")) -or
                -not (Test-Path (Join-Path $sqliteDir "sqlite3.h"))) {
                if ($backup) { try { Move-Item -LiteralPath $backup -Destination $sqliteDir -Force } catch { } }
                throw "post-install verification failed; previous SQLite directory restored"
            }
            if ($backup) { try { Remove-Item -LiteralPath $backup -Recurse -Force } catch { } }
            Write-OdryssOk "SQLite amalgamation installed at $sqliteDir"
        } finally {
            try { Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue } catch { }
        }
    } catch {
        Write-OdryssFail "SQLite download failed: $(Get-OdryssFailureDescription $_.Exception)"
        Write-Host ""
        Write-Host "  Manual fix:" -ForegroundColor Yellow
        Write-Host "    1. Open https://www.sqlite.org/download.html"
        Write-Host "    2. Download 'sqlite-amalgamation-<version>.zip' under 'Source Code'"
        Write-Host "    3. Extract sqlite3.c and sqlite3.h into  third_party\sqlite\"
        Write-Host ""
        Write-OdryssLog "FAIL: SQLite download failed"
        exit 1
    }
}

# ---------------------------------------------------------------------------
# Filter lists
# ---------------------------------------------------------------------------
if (-not $SkipFilters) {
    & (Join-Path $PSScriptRoot "fetch_filters.ps1") -RepoRoot $repo
}

# ---------------------------------------------------------------------------
# Branding binaries (ico/png) - included in the repo; Python only needed
# to regenerate them.
# ---------------------------------------------------------------------------
if (-not (Test-Path (Join-Path $repo "assets\branding\odryss.ico"))) {
    Write-OdryssInfo "Generating brand assets..."
    if (Get-Command python -ErrorAction SilentlyContinue) {
        python (Join-Path $PSScriptRoot "make_icons.py")
        if ($LASTEXITCODE -ne 0) {
            Write-OdryssWarn "Could not generate brand assets. Try: pip install pillow"
        }
    } else {
        Write-OdryssWarn "odryss.ico missing and Python not installed."
        Write-OdryssWarn "Install Python and run: pip install pillow  then  python scripts\make_icons.py"
    }
}

# ---------------------------------------------------------------------------
# TypeScript UI build (optional: compiled .js is committed)
# ---------------------------------------------------------------------------
if (-not $SkipUi) {
    & (Join-Path $PSScriptRoot "build_ui.ps1")
    if ($LASTEXITCODE -ne 0) {
        Write-OdryssWarn "UI build failed; ODRYSS will start but internal pages will 404 until it succeeds."
    }
}

Write-Host ""
Write-Host "Dependencies ready. Next: scripts\build.ps1 -Config Release"
