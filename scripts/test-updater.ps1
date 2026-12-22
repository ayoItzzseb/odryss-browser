# ============================================================================
# ODRYSS - end-to-end auto-updater test (offline, against a loopback server).
#
# Exercises the REAL production update path without touching GitHub and
# without modifying your installed browser:
#
#   1. creates a throwaway Ed25519 signing key with odryss_sign;
#   2. builds a tiny local "new release" (real portable runtime zipped as the
#      package) and signs its update-manifest.json;
#   3. serves the feed + assets from a loopback HTTP server
#      (odryss_update_probe --serve) in the exact GitHub API JSON shape;
#   4. runs odryss_update_probe --check, which uses the same UpdateConfig,
#      HttpGet, SelectRelease, Ed25519 verification, manifest validation,
#      download and SHA-256/checksums.txt cross-check as the browser:
#        - the genuine signed release is accepted and downloaded;
#        - a TAMPERED manifest is rejected by the signature check;
#        - a release with NO signature asset is ignored;
#        - the wrong public key is rejected;
#   5. (unless -SkipApply) stages the downloaded package in an isolated
#      update directory (ODRYSS_USER_DIR), runs the real apply_update.ps1
#      against a portable install copy, lets it relaunch the real ODRYSS
#      browser, and verifies the health marker, last-success.txt and the
#      swapped files. The relaunched browser is closed afterwards.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-updater.ps1
#   ... -SkipApply       only the feed/signature/download checks (fast)
#   ... -Keep            keep the work directory for inspection
#   ... -WorkDir <dir>   use a specific work directory
#   ... -InstallerPath <setup.exe> install that build before testing its updater
#
# Requires a prior build (scripts\build.ps1): odryss_sign.exe,
# odryss_update_probe.exe and the Release portable runtime must exist.
# ============================================================================
param(
    [switch]$SkipApply,
    [switch]$Keep,
    [string]$WorkDir = "",
    [string]$InstallerPath = "",
    [string]$CurrentVersion = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$tools = Join-Path $root "build\tools\Release"
$signer = Join-Path $tools "odryss_sign.exe"
$probe = Join-Path $tools "odryss_update_probe.exe"
$releaseDir = Join-Path $root "build\Release"
$manifestScript = Join-Path $root "scripts\make_update_manifest.ps1"
$applyScript = Join-Path $root "scripts\apply_update.ps1"

if ($InstallerPath) {
    if (-not (Test-Path -LiteralPath $InstallerPath)) {
        Write-Host "FAIL: installer not found: $InstallerPath" -ForegroundColor Red
        exit 1
    }
    $InstallerPath = (Resolve-Path -LiteralPath $InstallerPath).Path
}

foreach ($p in @($signer, $probe, $applyScript, $manifestScript,
                 (Join-Path $releaseDir "odryss.exe"),
                 (Join-Path $releaseDir "odryss.dll"))) {
    if (-not (Test-Path -LiteralPath $p)) {
        Write-Host "FAIL: missing $p - run scripts\build.ps1 first." -ForegroundColor Red
        exit 1
    }
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$script:Pass = 0
$script:Fail = 0
function Check([bool]$condition, [string]$label, [string]$detail = "") {
    if ($condition) {
        $script:Pass++
        Write-Host ("  PASS  {0}" -f $label) -ForegroundColor Green
    } else {
        $script:Fail++
        Write-Host ("  FAIL  {0} {1}" -f $label, $detail) -ForegroundColor Red
    }
}

function Invoke-Native([string]$exe, [string[]]$arguments) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $out = & $exe @arguments 2>&1 | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    return @{ Code = $code; Output = $out }
}

function Copy-Tree([string]$src, [string]$dst) {
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    foreach ($item in Get-ChildItem -LiteralPath $src -Force) {
        $target = Join-Path $dst $item.Name
        if ($item.PSIsContainer) {
            Copy-Tree $item.FullName $target
        } else {
            try {
                New-Item -ItemType HardLink -Path $target -Target $item.FullName -Force -ErrorAction Stop | Out-Null
            } catch {
                Copy-Item -LiteralPath $item.FullName -Destination $target -Force
            }
        }
    }
}

function Read-ResultJson([string]$text) {
    $line = ($text -split "`r?`n" | Where-Object { $_.Trim().StartsWith("{") } | Select-Object -Last 1)
    if (-not $line) { return $null }
    try { return $line | ConvertFrom-Json } catch { return $null }
}

# Runtime files copied into the portable test install / test package. Skips
# build-only outputs (tests, import libs, symbols).
function Copy-Runtime([string]$dst, [string]$versionText, [bool]$marker) {
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    foreach ($item in Get-ChildItem -LiteralPath $releaseDir -Force) {
        if ($item.PSIsContainer) {
            if ($item.Name -eq "assets" -or $item.Name -eq "locales" -or $item.Name -eq "ui") {
                Copy-Tree $item.FullName (Join-Path $dst $item.Name)
            }
            continue
        }
        if ($item.Name -eq "odryss_tests.exe") { continue }
        if ($item.Extension -in @(".lib", ".exp", ".pdb")) { continue }
        try {
            New-Item -ItemType HardLink -Path (Join-Path $dst $item.Name) -Target $item.FullName -Force -ErrorAction Stop | Out-Null
        } catch {
            Copy-Item -LiteralPath $item.FullName -Destination (Join-Path $dst $item.Name) -Force
        }
    }
    Copy-Item -LiteralPath $applyScript -Destination (Join-Path $dst "apply_update.ps1") -Force
    Set-Content -LiteralPath (Join-Path $dst "version.txt") -Value $versionText -Encoding ASCII
    if ($marker) {
        Set-Content -LiteralPath (Join-Path $dst "UPDATE_TEST_MARKER.txt") `
            -Value "installed by scripts/test-updater.ps1" -Encoding ASCII
    }
}

# ---------------------------------------------------------------------------
# Work directory + versions
# ---------------------------------------------------------------------------
if (-not $WorkDir) {
    $WorkDir = Join-Path $env:TEMP ("odryss-updater-test-" + (Get-Date -Format "yyyyMMdd-HHmmss"))
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$WorkDir = (Resolve-Path -LiteralPath $WorkDir).Path

if (-not $CurrentVersion) {
    $CurrentVersion = "0.0.0"
    foreach ($line in (Get-Content -LiteralPath (Join-Path $root "CMakeLists.txt"))) {
        if ($line -match 'ODRYSS_VERSION\s+"([0-9]+\.[0-9]+\.[0-9]+(?:-beta\.[0-9]+)?)"') { $CurrentVersion = $matches[1]; break }
    }
}
$currentVersion = $CurrentVersion
$versionCore = ($CurrentVersion -split '-')[0]
$vparts = $versionCore.Split('.')
$newVersion = "{0}.{1}.{2}" -f $vparts[0], $vparts[1], ([int]$vparts[2] + 1)
$tag = "v$newVersion"
$zipName = "odryss-windows-x64-$tag.zip"

$keyDir = Join-Path $WorkDir "keys"
$stage = Join-Path $WorkDir "stage"
$pkgRoot = Join-Path $WorkDir "pkgroot"
$installDir = Join-Path $WorkDir "install"
$userDir = Join-Path $WorkDir "userdir"
$updateDir = Join-Path $userDir "update"
foreach ($d in @($keyDir, $stage, $pkgRoot, $installDir, $userDir, $updateDir)) {
    New-Item -ItemType Directory -Force -Path $d | Out-Null
}

Write-Host ""
Write-Host "ODRYSS updater end-to-end test" -ForegroundColor Cyan
Write-Host "  installed version : $currentVersion"
Write-Host "  test release      : $newVersion ($tag)"
Write-Host "  work directory    : $WorkDir"
Write-Host ""

$server = $null
$serverProc = $null
$exitCode = 0

try {
    # -----------------------------------------------------------------------
    # 1. Throwaway signing key
    # -----------------------------------------------------------------------
    Write-Host "[1/5] Signing key"
    $keyFile = Join-Path $keyDir "test-update.key"
    $pubFile = Join-Path $keyDir "test-update.pub"
    $r = Invoke-Native $signer @("keygen", $keyFile, $pubFile)
    Check ($r.Code -eq 0 -and (Test-Path $keyFile) -and (Test-Path $pubFile)) "odryss_sign keygen"
    $pubHex = ((Get-Content -LiteralPath $pubFile) | Where-Object { $_ -match '^public-hex:' } | Select-Object -First 1)
    $pubHex = ($pubHex -replace '^public-hex:\s*', '').Trim()
    Check ($pubHex.Length -eq 64) "public key hex parsed"

    # A second key that must NOT verify the manifest.
    $otherKey = Join-Path $keyDir "other.key"
    $otherPub = Join-Path $keyDir "other.pub"
    [void](Invoke-Native $signer @("keygen", $otherKey, $otherPub))
    $otherHex = ((Get-Content -LiteralPath $otherPub) | Where-Object { $_ -match '^public-hex:' } | Select-Object -First 1)
    $otherHex = ($otherHex -replace '^public-hex:\s*', '').Trim()

    # -----------------------------------------------------------------------
    # 2. Build the test release package and prepare the installed version
    # -----------------------------------------------------------------------
    Write-Host "[2/5] Test package and install"
    if ($InstallerPath) {
        $setupArgs = "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /DIR=`"$installDir`""
        $setupProcess = Start-Process -FilePath $InstallerPath -ArgumentList $setupArgs -Wait -PassThru
        Check ($setupProcess.ExitCode -eq 0) "Setup.exe installs into an isolated per-user directory" ("(exit $($setupProcess.ExitCode))")
        if ($setupProcess.ExitCode -ne 0) { throw "Setup.exe failed with exit code $($setupProcess.ExitCode)" }
        $installedVersion = (Get-Content -LiteralPath (Join-Path $installDir "version.txt") -Raw).Trim()
        Check ((Test-Path -LiteralPath (Join-Path $installDir "odryss.exe")) -and
               $installedVersion -eq $currentVersion) "installed Setup.exe files match version $currentVersion"
    } else {
        Copy-Runtime $installDir $currentVersion $false
    }
    Copy-Runtime $pkgRoot $newVersion $true
    $zipPath = Join-Path $stage $zipName
    [System.IO.Compression.ZipFile]::CreateFromDirectory(
        $pkgRoot, $zipPath, [System.IO.Compression.CompressionLevel]::Fastest, $false)
    $zipSha = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    Check ((Test-Path $zipPath) -and ((Get-Item $zipPath).Length -gt 1000000)) "package zip created with the portable runtime" ("({0:N1} MB)" -f ((Get-Item $zipPath).Length / 1MB))

    # -----------------------------------------------------------------------
    # 3. Loopback release server (same JSON shape as the GitHub API)
    # -----------------------------------------------------------------------
    Write-Host "[3/5] Loopback release server"
    $portFile = Join-Path $WorkDir "server.port"
    $serverOut = Join-Path $WorkDir "server.out"
    $serverErr = Join-Path $WorkDir "server.err"
    $serverArgs = "--serve `"$stage`" --feed `"$(Join-Path $WorkDir 'feed.json')`" --port 0 --port-file `"$portFile`""
    $serverProc = Start-Process -FilePath $probe -ArgumentList $serverArgs -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $serverOut -RedirectStandardError $serverErr
    $port = 0
    $deadline = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path -LiteralPath $portFile) {
            $raw = (Get-Content -LiteralPath $portFile -Raw -ErrorAction SilentlyContinue)
            if ($raw -and $raw.Trim() -match '^\d+$') { $port = [int]$raw.Trim(); break }
        }
        Start-Sleep -Milliseconds 100
    }
    Check ($port -gt 0) "loopback server listening" "(port $port)"
    if ($port -le 0) { throw "the loopback server did not start" }
    $base = "http://127.0.0.1:$port"
    $assetBase = "$base/dl"

    # Signed manifest (real make_update_manifest.ps1 + real odryss_sign).
    $notesFile = Join-Path $WorkDir "notes.txt"
    Set-Content -LiteralPath $notesFile -Value "Local updater end-to-end test release." -Encoding UTF8
    $manifestOut = Join-Path $stage "update-manifest.json"
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $mkOut = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $manifestScript `
        -Version $newVersion -Tag $tag -RepoOwner ayoItzzseb -RepoName odryss-browser `
        -ZipPath $zipPath -Channel stable -NotesFile $notesFile -OutFile $manifestOut `
        -SignKeyFile $keyFile -SignerExe $signer -AssetBaseUrl $assetBase 2>&1 | Out-String
    $mkCode = $LASTEXITCODE
    $ErrorActionPreference = $prev
    $sigFile = "$manifestOut.sig"
    Check ($mkCode -eq 0 -and (Test-Path $manifestOut) -and (Test-Path $sigFile)) `
        "manifest generated and signed (update-manifest.json.sig)" ($mkOut.Trim() -replace "`r?`n", " | ")

    # Standalone verification with the test public key.
    $v = Invoke-Native $signer @("verify", $pubFile, $manifestOut, $sigFile)
    Check ($v.Code -eq 0) "odryss_sign verify accepts the signed manifest"
    $v2 = Invoke-Native $signer @("verify", $otherPub, $manifestOut, $sigFile)
    Check ($v2.Code -ne 0) "odryss_sign verify rejects the wrong public key"

    # checksums.txt + feed.
    $legacyStageZipName = "odryss-$newVersion.zip"
    $checksumLines = @(
        ("{0}  {1}" -f $zipSha, $zipName),
        ("{0}  {1}" -f $zipSha, $legacyStageZipName)
    )
    Set-Content -LiteralPath (Join-Path $stage "checksums.txt") `
        -Value $checksumLines -Encoding ASCII
    $assetNames = @($zipName, "update-manifest.json", "update-manifest.json.sig", "checksums.txt")
    $assets = @()
    foreach ($n in $assetNames) {
        $assets += [ordered]@{ name = $n; browser_download_url = "$assetBase/$n" }
    }
    $feed = @([ordered]@{
        tag_name     = $tag
        draft        = $false
        prerelease   = $false
        body         = "Local updater end-to-end test release."
        published_at = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
        assets       = $assets
    })
    $feedJson = ConvertTo-Json -InputObject $feed -Depth 6
    $feedPath = Join-Path $WorkDir "feed.json"
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($feedPath, $feedJson, $utf8NoBom)
    # Same release, but without the detached signature asset in the feed.
    $feedNoSig = @([ordered]@{
        tag_name     = $tag
        draft        = $false
        prerelease   = $false
        body         = "Local updater end-to-end test release."
        published_at = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
        assets       = @($assets | Where-Object { $_.name -ne "update-manifest.json.sig" })
    })
    $feedNoSigJson = ConvertTo-Json -InputObject $feedNoSig -Depth 6

    # -----------------------------------------------------------------------
    # 4. The real updater pipeline (probe --check)
    # -----------------------------------------------------------------------
    Write-Host "[4/5] Update pipeline (signature, manifest, download, checksum)"
    $env:ODRYSS_UPDATE_TEST = "1"
    $env:ODRYSS_UPDATE_API_BASE = $base
    $env:ODRYSS_UPDATE_PUBKEY = $pubHex

    # 4a. Genuine signed release.
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -eq 0 -and $res -and $res.ok -and $res.version -eq $newVersion) `
        "signed release accepted, package downloaded and hash-verified" `
        ("(exit $($r.Code): " + $r.Output.Trim() + ")")

    # A matching digest attached to another asset name must not satisfy the
    # checksum check for the signed package URL.
    $checksumsPath = Join-Path $stage "checksums.txt"
    $originalChecksums = [System.IO.File]::ReadAllText($checksumsPath)
    [System.IO.File]::WriteAllText($checksumsPath,
        ("{0}  unrelated-package.zip`n" -f $zipSha), [System.Text.Encoding]::ASCII)
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'checksums')) `
        "package rejected when the correct SHA-256 is listed under another filename" ("(error: " + $res.error + ")")
    [System.IO.File]::WriteAllText($checksumsPath, $originalChecksums, [System.Text.Encoding]::ASCII)

    # A valid manifest hash is not enough: checksums.txt must independently
    # contain the matching package entry as well.
    [System.IO.File]::WriteAllText($checksumsPath,
        (("0" * 64) + "  " + $zipName + "`n"), [System.Text.Encoding]::ASCII)
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'checksum')) `
        "package rejected when checksums.txt contains the wrong SHA-256" ("(error: " + $res.error + ")")
    [System.IO.File]::WriteAllText($checksumsPath, $originalChecksums, [System.Text.Encoding]::ASCII)

    # 4b. Tampered manifest bytes -> signature must reject before parsing.
    $originalManifest = [System.IO.File]::ReadAllBytes($manifestOut)
    $tamperedText = ([System.Text.Encoding]::UTF8.GetString($originalManifest)) -replace 'Local updater end-to-end test release', 'TAMPERED release notes'
    [System.IO.File]::WriteAllText($manifestOut, $tamperedText, (New-Object System.Text.UTF8Encoding($false)))
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'signature')) `
        "tampered manifest rejected by Ed25519 signature check" ("(error: " + $res.error + ")")
    [System.IO.File]::WriteAllBytes($manifestOut, $originalManifest)

    # 4c. Signature asset not listed in the feed -> release ignored entirely.
    [System.IO.File]::WriteAllText($feedPath, $feedNoSigJson, $utf8NoBom)
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'no newer signed release')) `
        "release without update-manifest.json.sig asset in the feed is ignored" ("(error: " + $res.error + ")")
    [System.IO.File]::WriteAllText($feedPath, $feedJson, $utf8NoBom)

    # 4c2. Signature asset listed but download fails (HTTP 404) -> fail closed.
    Move-Item -LiteralPath $sigFile -Destination "$sigFile.hidden" -Force
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'signature')) `
        "unreachable signature asset fails closed (no unsigned update)" ("(error: " + $res.error + ")")
    Move-Item -LiteralPath "$sigFile.hidden" -Destination $sigFile -Force

    # 4d. Wrong trusted key -> signature must not verify.
    $env:ODRYSS_UPDATE_PUBKEY = $otherHex
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'signature')) `
        "manifest signed by a different key is rejected" ("(error: " + $res.error + ")")
    $env:ODRYSS_UPDATE_PUBKEY = $pubHex

    # 4e. Up-to-date check: asking as the new version finds nothing.
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $newVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    Check ($r.Code -ne 0 -and $res -and (-not $res.ok) -and ($res.error -match 'no newer')) `
        "installed version equal to the release reports up to date"

    # Final genuine check to obtain the verified package path.
    $r = Invoke-Native $probe @("--check", "--channel", "stable", "--app-version", $currentVersion, "--stage-dir", $stage)
    $res = Read-ResultJson $r.Output
    $verifiedPackage = $null
    if ($res -and $res.ok) { $verifiedPackage = $res.packagePath }
    Check ($verifiedPackage -and (Test-Path -LiteralPath $verifiedPackage)) "verified package staged for apply"

    # -----------------------------------------------------------------------
    # 5. Real apply_update.ps1 swap + real browser relaunch + health marker
    # -----------------------------------------------------------------------
    if (-not $SkipApply) {
        Write-Host "[5/5] apply_update.ps1 + relaunch + health check"
        $stagedPackage = Join-Path $updateDir ("odryss-" + $newVersion + ".zip")
        Copy-Item -LiteralPath $verifiedPackage -Destination $stagedPackage -Force
        $taskPath = Join-Path $updateDir "install-task.json"
        $task = [ordered]@{
            version          = $newVersion
            pid              = 0
            installDir       = $installDir
            packagePath      = $stagedPackage
            sha256           = $zipSha
            updateDir        = $updateDir
            healthTimeoutSec = 90
            logPath          = (Join-Path $updateDir "apply-update.log")
        }
        $taskJson = ConvertTo-Json -InputObject $task -Depth 3
        [System.IO.File]::WriteAllText($taskPath, $taskJson, (New-Object System.Text.UTF8Encoding($false)))

        # The relaunched browser inherits this environment: isolated user data
        # + update dir, and no test-mode updater overrides.
        $env:ODRYSS_USER_DIR = $userDir
        Remove-Item Env:ODRYSS_UPDATE_TEST -ErrorAction SilentlyContinue
        Remove-Item Env:ODRYSS_UPDATE_API_BASE -ErrorAction SilentlyContinue
        Remove-Item Env:ODRYSS_UPDATE_PUBKEY -ErrorAction SilentlyContinue

        $prev = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        $applyOut = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $applyScript -TaskFile $taskPath 2>&1 | Out-String
        $applyCode = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($applyCode -ne 0) { Write-Host $applyOut -ForegroundColor DarkYellow }

        $logPath = Join-Path $updateDir "apply-update.log"
        $logText = if (Test-Path $logPath) { Get-Content -LiteralPath $logPath -Raw } else { "" }
        $successPath = Join-Path $updateDir "last-success.txt"
        $successText = if (Test-Path $successPath) { Get-Content -LiteralPath $successPath -Raw } else { "" }

        Check ($applyCode -eq 0) "apply_update.ps1 exited 0" ("(exit $applyCode)")
        Check ($logText -match 'UPDATE COMPLETE') "apply-update.log records UPDATE COMPLETE"
        Check ($successText -match ("version=" + [regex]::Escape($newVersion))) "last-success.txt records version $newVersion"
        Check ((Test-Path -LiteralPath (Join-Path $installDir "UPDATE_TEST_MARKER.txt")) -and
               ((Get-Content -LiteralPath (Join-Path $installDir "version.txt") -Raw).Trim() -eq $newVersion)) `
            "new package files swapped into the install directory"
        Check ((Test-Path -LiteralPath (Join-Path $installDir "apply_update.ps1"))) "apply_update.ps1 is present after the swap"
        Check (-not (Test-Path -LiteralPath (Join-Path $updateDir "install-pending"))) "install-pending cleared"
        Check (-not (Test-Path -LiteralPath (Join-Path $updateDir "health-ok"))) "health-ok consumed and cleaned up"
        $browserLog = Join-Path $userDir "logs\odryss.log"
        $browserStarted = $false
        if (Test-Path -LiteralPath $browserLog) {
            $browserStarted = (Get-Content -LiteralPath $browserLog -Raw) -match 'startup: CEF initialized'
        }
        Check $browserStarted "relaunched ODRYSS browser started and wrote its health marker"

        # Close the relaunched test browser (and its CEF child processes).
        $installPrefix = $installDir.TrimEnd('\') + '\'
        for ($i = 0; $i -lt 6; $i++) {
            $procs = @(Get-CimInstance Win32_Process -Filter "Name='odryss.exe'" -ErrorAction SilentlyContinue |
                Where-Object { $_.ExecutablePath -and $_.ExecutablePath.StartsWith($installPrefix, [System.StringComparison]::OrdinalIgnoreCase) })
            if ($procs.Count -eq 0) { break }
            foreach ($p in $procs) {
                try { Stop-Process -Id $p.ProcessId -Force -ErrorAction SilentlyContinue } catch { }
            }
            Start-Sleep -Milliseconds 600
        }
    } else {
        Write-Host "[5/5] apply_update.ps1 swap skipped (-SkipApply)" -ForegroundColor DarkGray
    }
    # Keep the server running until here so a relaunched browser's timer can't
    # see connection failures in its log.
}
catch {
    $script:Fail++
    Write-Host ("  FAIL  unexpected error: " + $_.Exception.Message) -ForegroundColor Red
}
finally {
    if ($serverProc -and -not $serverProc.HasExited) {
        try { Stop-Process -Id $serverProc.Id -Force -ErrorAction SilentlyContinue } catch { }
    }
    if ($InstallerPath -and -not $Keep) {
        $uninstaller = Join-Path $installDir "unins000.exe"
        if (Test-Path -LiteralPath $uninstaller) {
            try {
                $uninstallProcess = Start-Process -FilePath $uninstaller `
                    -ArgumentList "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART" -Wait -PassThru
                if ($uninstallProcess.ExitCode -ne 0) {
                    $script:Fail++
                    Write-Host "  FAIL  test installer uninstaller returned $($uninstallProcess.ExitCode)" -ForegroundColor Red
                }
            } catch {
                $script:Fail++
                Write-Host ("  FAIL  could not remove test install: " + $_.Exception.Message) -ForegroundColor Red
            }
        } else {
            $script:Fail++
            Write-Host "  FAIL  test installer uninstaller was missing" -ForegroundColor Red
        }
    }
    Remove-Item Env:ODRYSS_UPDATE_TEST -ErrorAction SilentlyContinue
    Remove-Item Env:ODRYSS_UPDATE_API_BASE -ErrorAction SilentlyContinue
    Remove-Item Env:ODRYSS_UPDATE_PUBKEY -ErrorAction SilentlyContinue
    Remove-Item Env:ODRYSS_USER_DIR -ErrorAction SilentlyContinue
    if ($script:Fail -ne 0) { $exitCode = 1 }
    if ($Keep) {
        Write-Host ""
        Write-Host "Work directory kept: $WorkDir"
    } else {
        Start-Sleep -Milliseconds 400
        try { Remove-Item -LiteralPath $WorkDir -Recurse -Force -ErrorAction SilentlyContinue } catch { }
    }
}

Write-Host ""
if ($exitCode -eq 0) {
    Write-Host ("UPDATER TEST PASSED ({0} checks)" -f $script:Pass) -ForegroundColor Green
} else {
    Write-Host ("UPDATER TEST FAILED ({0} passed, {1} failed)" -f $script:Pass, $script:Fail) -ForegroundColor Red
}
exit $exitCode
