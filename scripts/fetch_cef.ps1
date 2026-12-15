# ============================================================================
# ODRYSS - fetches and installs the CEF binary distribution (windows64
# minimal). Rewritten for reliability (v0.9.2 bootstrap repair):
#
#   * downloads with BITS / .NET streaming / curl / Invoke-WebRequest,
#     whichever works first - curl is NOT required (it cannot reach the
#     CDN on some machines: Schannel timeouts while the .NET stack works);
#   * resumable downloads via validated HTTP Range + If-Range/ETag with
#     temporary .part files - a partial download is never appended blindly;
#   * archives are validated before use: exact size vs. Content-Length,
#     bzip2 magic bytes, full tar listing (decompresses the archive, so a
#     truncated or corrupt bzip2 stream is rejected) and a path-traversal
#     scan of every entry name;
#   * extraction happens in a staging directory and the previous CEF
#     installation is only replaced after the new one has passed full
#     validation (with automatic backup/restore);
#   * a valid CEF install is never destroyed by a failed download;
#   * completed archives are kept in third_party\cache for later re-runs.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts\fetch_cef.ps1
#   (see param block below for options)
# ============================================================================
param(
    [string]$Version = "158.0.7+g8900448+chromium-158.0.8127.108",

    # Repository third_party root. Defaults to <repo>\third_party.
    # Overridable for tests.
    [string]$ThirdPartyRoot = "",

    # Override the full download URL (tests / mirrors).
    [string]$CefUrl = "",

    # Download method order, comma separated: Bits, Net, Curl, Iwr.
    [string]$Methods = "Bits,Net,Curl,Iwr",

    [int]$ConnectTimeoutSec = 30,
    [int]$ReadTimeoutSec = 90,
    [int]$MaxAttemptsPerMethod = 3,
    [int]$RetryDelaySec = 4,

    # Re-download and reinstall even if CEF looks valid.
    [switch]$Force,

    # Debug/diagnostic escape hatch - NOT recommended (a truncated archive
    # would then pass the pre-extract checks on size alone).
    [switch]$SkipIntegrityCheck,

    # Minimum plausible archive size. Real CEF windows64 archives are
    # ~173 MB; tests use tiny fake archives and override this.
    [long]$MinArchiveSize = 100MB,

    # tar executable override (tests on non-Windows machines).
    [string]$TarExe = "",

    # Suppress Write-Progress (harness/log friendliness).
    [switch]$Quiet,

    # Test hook: verify an existing install and exit (no download).
    [switch]$CheckOnly
)

$ErrorActionPreference = "Stop"

$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking

if ($Quiet) { Set-OdryssQuiet $true }
Set-OdryssBootstrapLog (Join-Path (Join-Path $repo "build") "fetch_cef.log")

if (-not $ThirdPartyRoot) { $ThirdPartyRoot = Join-Path $repo "third_party" }
$methodList = @($Methods -split "\s*,\s*" | Where-Object { $_ })
$thirdParty = $ThirdPartyRoot
$cacheDir   = Join-Path $thirdParty "cache"
$dest       = Join-Path $thirdParty "cef"
$archive    = Join-Path $cacheDir ("cef_binary_{0}_windows64_minimal.tar.bz2" -f $Version)
$part       = "$archive.part"

if (-not $CefUrl) {
    $CefUrl = "https://cef-builds.spotifycdn.com/cef_binary_${Version}_windows64_minimal.tar.bz2"
}

function Write-FinalFail([string]$message) {
    Write-Host ""
    Write-Host "  CEF setup FAILED: $message" -ForegroundColor Red
    Write-Host ""
    Write-Host "  Recovery options:" -ForegroundColor Yellow
    Write-Host "    1. Re-run this script (downloads resume from the partial file)."
    Write-Host "    2. Download manually with any browser:"
    Write-Host "         $CefUrl"
    Write-Host "       and save it as:"
    Write-Host "         $archive"
    Write-Host "       then re-run this script - it will use the saved file."
    Write-Host "    3. Check firewall / antivirus if every method reports timeouts."
    Write-Host ""
    Write-OdryssLog "FAIL: $message"
    exit 1
}

try {
    $overall = [System.Diagnostics.Stopwatch]::StartNew()
    Write-OdryssInfo "CEF fetch started"
    Write-OdryssInfo "target: $CefUrl"

    # -- Resolve tar early (needed for integrity + extraction) ---------------
    if (-not $TarExe) { $TarExe = Resolve-OdryssTar }
    if (-not $TarExe) {
        Write-FinalFail "no usable 'tar' found. Windows 10 1803+ ships C:\Windows\System32\tar.exe - if it is missing, extract the archive manually with 7-Zip (twice) into third_party\cef\"
    }

    # -- Existing install -----------------------------------------------------
    if (-not $Force) {
        $installed = Test-OdryssCefDirectory -CefDir $dest
        if ($installed -and $installed.Valid) {
            $label = "CEF"
            if ($installed.Version) { $label = "CEF $($installed.Version)" }
            if ($installed.Platform) { $label += " ($($installed.Platform))" }
            Write-OdryssOk "$label already installed at $dest (delete that folder or use -Force to re-fetch)"
            exit 0
        }
    }

    New-Item -ItemType Directory -Force -Path $cacheDir | Out-Null

    # -- Migrate archives from the pre-0.9.2 location -------------------------
    $legacyArchive = Join-Path $thirdParty "cef_windows64.tar.bz2"
    if ((Test-Path -LiteralPath $legacyArchive) -and -not (Test-Path -LiteralPath $archive)) {
        try {
            Move-Item -LiteralPath $legacyArchive -Destination $archive -Force
            Write-OdryssInfo "moved previous download into the cache: $archive"
        } catch { }
    }
    $legacyExtract = Join-Path $thirdParty "cef_extract"
    if (Test-Path -LiteralPath $legacyExtract) {
        try { Remove-Item -LiteralPath $legacyExtract -Recurse -Force } catch { }
    }

    if ($CheckOnly) {
        Write-OdryssWarn "CheckOnly: no CEF install present and no download requested"
        exit 1
    }

    # -- Ask the server what it has (non-fatal) -------------------------------
    $info = Get-OdryssHttpFileInfo -Url $CefUrl -ConnectTimeoutSec $ConnectTimeoutSec -ReadTimeoutSec $ReadTimeoutSec
    $serverSize = 0
    $serverEtag = ""
    $serverRanges = $false
    if ($info) {
        $serverSize = $info.Length
        $serverEtag = $info.ETag
        $serverRanges = $info.AcceptRanges
        $etagLabel = $serverEtag
        if (-not $etagLabel) { $etagLabel = "<none>" }
        Write-OdryssInfo ("server reports: {0}, Accept-Ranges={1}, ETag={2}" -f `
            (Format-OdryssBytes $serverSize), $serverRanges, $etagLabel)
    } else {
        # Fall back to the metadata sidecar written by a previous run.
        $metaFile = "$archive.meta.json"
        if (Test-Path -LiteralPath $metaFile) {
            try {
                $meta = Get-Content -LiteralPath $metaFile -Raw | ConvertFrom-Json
                if ($meta.url -eq $CefUrl -and $meta.size) {
                    $serverSize = [long]$meta.size
                    $serverEtag = "$($meta.etag)"
                    $serverRanges = [bool]$meta.acceptRanges
                    Write-OdryssInfo "using cached server info from previous run: $([Math]::Round($serverSize / 1MB, 1)) MB"
                }
            } catch { }
        }
        if ($serverSize -le 0) {
            Write-OdryssWarn "could not query the server size beforehand - validation will rely on the 100 MB floor, the bzip2 magic bytes and the full tar integrity check"
        }
    }

    # -- Reuse / triage an existing archive -----------------------------------
    $haveArchive = $false
    if (Test-Path -LiteralPath $archive) {
        $size = (Get-Item -LiteralPath $archive).Length
        $magicOk = Test-OdryssBzip2Magic -Path $archive
        if ($serverSize -gt 0) {
            if ($size -eq $serverSize -and $magicOk) {
                Write-OdryssOk ("reusing the previously downloaded archive ({0} matches the server size)" -f (Format-OdryssBytes $size))
                $haveArchive = $true
            } elseif ($size -gt $serverSize) {
                Write-OdryssWarn ("existing archive is larger than the server file ({0:N0} > {1:N0} bytes) - quarantining it as invalid" -f $size, $serverSize)
                Move-Item -LiteralPath $archive -Destination "$archive.invalid-$PID" -Force
            } else {
                # Smaller than the server file -> it is a partial download.
                # Keep it as the resumable .part (never append blindly - the
                # downloader validates the Range against the server).
                # If a .part from an earlier run already exists, keep the
                # larger of the two as the resume base.
                if ((Test-Path -LiteralPath $part) -and (Get-Item -LiteralPath $part).Length -ge $size) {
                    Write-OdryssInfo ("existing archive is incomplete ({0} of {1}) - the longer .part file is kept as resume base" -f (Format-OdryssBytes $size), (Format-OdryssBytes $serverSize))
                    Remove-Item -LiteralPath $archive -Force
                } else {
                    Write-OdryssInfo ("existing archive is incomplete ({0} of {1}) - keeping it as a resume base" -f (Format-OdryssBytes $size), (Format-OdryssBytes $serverSize))
                    if (Test-Path -LiteralPath $part) { Remove-Item -LiteralPath $part -Force }
                    Move-Item -LiteralPath $archive -Destination $part -Force
                }
            }
        } else {
            if ($magicOk -and $size -ge $MinArchiveSize) {
                Write-OdryssOk ("reusing the previously downloaded archive ({0}; server size unknown - integrity will be checked before extraction)" -f (Format-OdryssBytes $size))
                $haveArchive = $true
            } else {
                Write-OdryssWarn ("existing archive looks invalid ({0}) - quarantining it" -f (Format-OdryssBytes $size))
                Move-Item -LiteralPath $archive -Destination "$archive.invalid-$PID" -Force
            }
        }
    }

    # -- Download --------------------------------------------------------------
    if (-not $haveArchive) {
        Write-OdryssInfo ("downloading CEF {0} (windows64 minimal, ~173 MB)..." -f $Version)
        try {
            $dl = Invoke-OdryssDownload -Url $CefUrl -OutFile $archive `
                -Methods $methodList `
                -ServerSize $serverSize -ServerETag $serverEtag -ServerAcceptRanges $serverRanges `
                -ConnectTimeoutSec $ConnectTimeoutSec -ReadTimeoutSec $ReadTimeoutSec `
                -MaxAttemptsPerMethod $MaxAttemptsPerMethod -RetryDelaySec $RetryDelaySec
            $resumeNote = ""
            if ($dl.ResumedFrom -gt 0) { $resumeNote = ", resumed from {0}" -f (Format-OdryssBytes $dl.ResumedFrom) }
            Write-OdryssOk ("downloaded via '{0}': {1} in {2}s{3}" -f `
                $dl.Method, (Format-OdryssBytes $dl.Bytes), $dl.DurationSec, $resumeNote)
        } catch {
            Write-FinalFail $_.Exception.Message
        }
    }

    # -- Validate the archive BEFORE touching the install ---------------------
    $size = (Get-Item -LiteralPath $archive).Length
    if ($serverSize -gt 0 -and $size -ne $serverSize) {
        try { Move-Item -LiteralPath $archive -Destination $part -Force } catch { }
        Write-FinalFail ("archive size does not match the server file ({0:N0} vs {1:N0} bytes) - it was moved to the partial slot so the next run can resume" -f $size, $serverSize)
    }
    if ($size -lt $MinArchiveSize) {
        Write-FinalFail ("archive is only {0} - below the minimum plausible size" -f (Format-OdryssBytes $size))
    }
    if (-not (Test-OdryssBzip2Magic -Path $archive)) {
        try { Move-Item -LiteralPath $archive -Destination "$archive.invalid-$PID" -Force } catch { }
        Write-FinalFail "archive does not start with bzip2 magic bytes ('BZh9') - wrong or corrupted file (quarantined, not deleted)"
    }
    if (-not $SkipIntegrityCheck) {
        Write-OdryssInfo "verifying archive integrity (reads the whole archive once; bzip2 CRC is checked)..."
        $check = Test-OdryssTarArchive -ArchivePath $archive -TarExe $TarExe
        if (-not $check.Valid) {
            try { Move-Item -LiteralPath $archive -Destination "$archive.invalid-$PID" -Force } catch { }
            Write-FinalFail "$($check.Reason). The invalid copy was quarantined, not deleted - delete third_party\cache\*.invalid-* to free space."
        }
        Write-OdryssOk "archive integrity verified ($($check.Entries.Count) entries)"
    }

    # -- Extract into a staging directory -------------------------------------
    $staging = Join-Path $thirdParty (".cef-stage-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $staging | Out-Null
    Write-OdryssInfo "extracting into staging directory: $staging"
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $TarExe -xf $archive -C $staging
    $tarRc = $LASTEXITCODE
    $ErrorActionPreference = $prevEap
    if ($tarRc -ne 0) {
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "extraction failed (tar exit $tarRc). The verified archive was kept in the cache, the existing CEF install was NOT touched. Free disk space or AV interference are the usual causes."
    }

    # -- Validate the extracted tree -------------------------------------------
    $topDirs = @(Get-ChildItem -LiteralPath $staging -Directory -ErrorAction SilentlyContinue)
    $topFiles = @(Get-ChildItem -LiteralPath $staging -File -ErrorAction SilentlyContinue)
    if ($topDirs.Count -ne 1 -or $topFiles.Count -gt 0) {
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "unexpected archive layout (top level: $($topDirs.Count) folders, $($topFiles.Count) files; expected exactly one cef_binary_* folder)"
    }
    $newDir = $topDirs[0].FullName
    if ($topDirs[0].Name -notmatch "^cef_binary_") {
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "extracted folder is named '$($topDirs[0].Name)' - expected a cef_binary_* distribution"
    }
    $valid = Test-OdryssCefDirectory -CefDir $newDir -RequireWindows
    if (-not $valid -or -not $valid.Valid) {
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "extracted CEF distribution failed validation: $($valid.Reason)"
    }
    Write-OdryssOk "staged distribution validated ($($valid.Version) / $($valid.Platform))"

    # -- Install: replace the previous directory only after validation --------
    $backup = $null
    if (Test-Path -LiteralPath $dest) {
        $backup = "$dest.old-" + (Get-Date -Format "yyyyMMdd-HHmmss")
        try {
            Move-Item -LiteralPath $dest -Destination $backup -Force
            Write-OdryssInfo "moved previous installation to: $backup"
        } catch {
            try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
            Write-FinalFail "could not move the existing third_party\cef aside ($($_.Exception.Message)) - is a build process or explorer window using it? Close it and retry."
        }
    }
    try {
        Move-Item -LiteralPath $newDir -Destination $dest -Force
    } catch {
        if ($backup) {
            try { Move-Item -LiteralPath $backup -Destination $dest -Force } catch { }
        }
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "could not move the validated distribution into place ($($_.Exception.Message)); previous installation was restored"
    }

    $installedCheck = Test-OdryssCefDirectory -CefDir $dest -RequireWindows
    if (-not $installedCheck -or -not $installedCheck.Valid) {
        # Roll back to the previous installation if we have one.
        if ($backup) {
            if (Test-Path -LiteralPath $dest) {
                try { Remove-Item -LiteralPath $dest -Recurse -Force } catch { }
            }
            try { Move-Item -LiteralPath $backup -Destination $dest -Force } catch { }
        }
        try { Remove-Item -LiteralPath $staging -Recurse -Force } catch { }
        Write-FinalFail "post-install validation failed: $($installedCheck.Reason); previous installation restored"
    }

    if ($backup) {
        try { Remove-Item -LiteralPath $backup -Recurse -Force } catch {
            Write-OdryssWarn "could not remove the old backup $backup - delete it manually to free space"
        }
    }
    try { Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue } catch { }

    Write-OdryssOk "CEF installed at $dest"
    Write-OdryssInfo ("total time {0:N0}s; verified archive kept in {1} (delete it to reclaim ~173 MB)" -f `
        $overall.Elapsed.TotalSeconds, $cacheDir)
    exit 0
} catch {
    Write-FinalFail $_.Exception.Message
}
