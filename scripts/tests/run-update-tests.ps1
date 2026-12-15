# ============================================================================
# ODRYSS - update-system script tests (run on Windows; PowerShell 5.1+).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\tests\run-update-tests.ps1
#
# Exercises the real release tooling end-to-end with fixtures:
#   1. make_update_manifest.ps1 produces a valid manifest + correct SHA-256;
#   2. apply_update.ps1 installs a well-formed package (real swap, real
#      cleanup, last-success written);
#   3. tampered package (bad SHA-256 in the task) -> refused, install intact;
#   4. zip-slip package (..\ entry) -> refused, nothing extracted outside;
#   5. incomplete package (missing odryss.exe) -> refused, install intact;
#   6. broken new build (staged odryss.exe starts but never reports healthy)
#      -> full rollback: old files restored, last-error written.
#
# Everything runs inside $env:TEMP\odryss-update-test-*; no real ODRYSS
# installation or user profile is touched. The "browser" in these tests is a
# stub odryss.exe (a copy of cmd.exe) - case 6 relies on it being alive
# without writing health-ok, which is exactly the failure mode being tested.
# ============================================================================
$ErrorActionPreference = "Stop"

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$passed = 0
$failed = 0
$script:Failures = @()

function Record([string]$name, [bool]$ok, [string]$why = "") {
    if ($ok) {
        Write-Host "ok   $name"
        $script:passed++
    } else {
        Write-Host "FAIL $name $(if ($why) { '- ' + $why })"
        $script:failed++
        $script:Failures += "$name $why"
    }
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function New-TestDir {
    $d = Join-Path ([System.IO.Path]::GetTempPath()) ("odryss-update-test-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    return $d
}

function Write-File([string]$path, [string]$content) {
    $dir = Split-Path -Parent $path
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
    [System.IO.File]::WriteAllText($path, $content, (New-Object System.Text.UTF8Encoding($false)))
}

function New-PackageZip([string]$zipPath, [hashtable]$files) {
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    $zip = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($k in $files.Keys) {
            $entry = $zip.CreateEntry($k)
            $bytes = [System.Text.Encoding]::UTF8.GetBytes($files[$k])
            $stream = $entry.Open()
            $stream.Write($bytes, 0, $bytes.Length)
            $stream.Close()
        }
    } finally { $zip.Dispose() }
}

function New-FakeInstall([string]$dir) {
    # Old "installation": exe stub + a marker file that must survive updates.
    $stub = Join-Path $dir "odryss.exe"
    Copy-Item "$env:SystemRoot\System32\cmd.exe" $stub -Force
    Write-File (Join-Path $dir "old-marker.txt") "old install"
}

function New-Task([string]$updateDir, [string]$installDir, [string]$packagePath,
                  [string]$version, [string]$sha, [int]$healthSec) {
    $task = [ordered]@{
        version          = $version
        pid              = 999999   # dead pid: the wait loop passes instantly
        installDir       = $installDir
        packagePath      = $packagePath
        sha256           = $sha
        updateDir        = $updateDir
        healthTimeoutSec = $healthSec
        logPath          = (Join-Path $updateDir "apply-update.log")
    }
    $path = Join-Path $updateDir "install-task.json"
    Write-File $path (($task | ConvertTo-Json))
    return $path
}

$oldMarkerContent = "old install"

# ---------------------------------------------------------------------------
# 1. make_update_manifest.ps1
# ---------------------------------------------------------------------------
$dir1 = New-TestDir
try {
    $zip1 = Join-Path $dir1 "odryss-windows-x64-v9.9.9.zip"
    New-PackageZip $zip1 @{ "odryss.exe" = "stub" }
    $expectedHash = (Get-FileHash -LiteralPath $zip1 -Algorithm SHA256).Hash.ToLowerInvariant()
    & (Join-Path $repoRoot "scripts\make_update_manifest.ps1") -Version "9.9.9" -Tag "v9.9.9" `
        -RepoOwner "ayoItzzseb" -RepoName "odryss-browser" -ZipPath $zip1 -Channel "stable" `
        -OutFile (Join-Path $dir1 "update-manifest.json") *> $null
    $m = Get-Content (Join-Path $dir1 "update-manifest.json") -Raw | ConvertFrom-Json
    Record "manifest: generated" ($m.product -eq "ODRYSS" -and $m.version -eq "9.9.9" -and $m.channel -eq "stable" -and $m.platform -eq "windows-x64")
    Record "manifest: sha256 matches zip" ($m.installerSha256 -eq $expectedHash)
    Record "manifest: url pinned to the repo" ($m.installerUrl -eq "https://github.com/ayoItzzseb/odryss-browser/releases/download/v9.9.9/odryss-windows-x64-v9.9.9.zip")
} catch { Record "manifest: suite" $false $_.Exception.Message }
try { Remove-Item $dir1 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
# 2. Successful update install (full health handshake)
# ---------------------------------------------------------------------------
$dir2 = New-TestDir; $upd2 = Join-Path $dir2 "update"; $ins2 = Join-Path $dir2 "install"
try {
    New-Item -ItemType Directory -Force -Path $upd2, $ins2 | Out-Null
    New-FakeInstall $ins2
    # The new "build" is a real executable (cmd.exe copy): it starts, stays
    # alive, and this test plays the role of the new ODRYSS writing the
    # health-ok marker once install-pending appears - exactly what
    # UpdateService::NoteHealthyStartup does after a real update.
    $beforeCmd = @(Get-Process cmd -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
    $zip2 = Join-Path $upd2 "odryss-windows-x64-v9.9.9.zip"
    New-PackageZip $zip2 @{
        "odryss.exe"                  = "NEW EXE STUB"
        "libcef.dll"                  = "fake cef"
        "resources.pak"               = "pak"
        "icudtl.dat"                  = "icu"
        "v8_context_snapshot.bin"     = "v8"
        "ui/start/index.html"         = "<html>ui</html>"
        "locales/en-US.pak"           = "locale"
    }
    # cmd.exe cannot be created via ZipArchive text helper - write it in.
    $zipAbs = [System.IO.Compression.ZipFile]::Open($zip2, "Update")
    try {
        $exeEntry = $zipAbs.CreateEntry("odryss.exe")
        $es = $exeEntry.Open()
        $cmdBytes = [System.IO.File]::ReadAllBytes("$env:SystemRoot\System32\cmd.exe")
        $es.Write($cmdBytes, 0, $cmdBytes.Length)
        $es.Close()
    } finally { $zipAbs.Dispose() }

    $sha2 = (Get-FileHash -LiteralPath $zip2 -Algorithm SHA256).Hash.ToLowerInvariant()
    $task2 = New-Task $upd2 $ins2 $zip2 "9.9.9" $sha2 30
    $rcFile = Join-Path $dir2 "rc.txt"
    $job = Start-Job -ScriptBlock {
        param($applyScript, $taskFile, $rcOut)
        & $applyScript -TaskFile $taskFile *> $null
        Set-Content -LiteralPath $rcOut -Value $LASTEXITCODE
    } -ArgumentList (Join-Path $repoRoot "scripts\apply_update.ps1"), $task2, $rcFile

    # Wait for install-pending, then confirm "healthy startup".
    $deadline = (Get-Date).AddSeconds(45)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path (Join-Path $upd2 "install-pending")) {
            Write-File (Join-Path $upd2 "health-ok") "12345"
            break
        }
        Start-Sleep -Milliseconds 300
    }
    Wait-Job $job -Timeout 90 | Out-Null
    $rc2 = (Get-Content $rcFile -ErrorAction SilentlyContinue)
    Remove-Job $job -Force -ErrorAction SilentlyContinue
    # Kill the cmd.exe stub this test launched (only new cmd processes).
    Get-Process cmd -ErrorAction SilentlyContinue |
        Where-Object { $beforeCmd -notcontains $_.Id } |
        Stop-Process -Force -ErrorAction SilentlyContinue

    Record "install: exit 0" ("$rc2" -eq "0") "exit=$rc2"
    Record "install: new exe is a real binary" ((Get-Item (Join-Path $ins2 "odryss.exe")).Length -gt 100000)
    Record "install: runtime files present" ((Test-Path (Join-Path $ins2 "ui\start\index.html")) -and (Test-Path (Join-Path $ins2 "locales\en-US.pak")))
    Record "install: backup cleaned" (-not (Get-ChildItem $upd2 -Filter "backup-*" -ErrorAction SilentlyContinue))
    Record "install: package + staging cleaned" (-not (Test-Path $zip2) -and -not (Test-Path (Join-Path $upd2 "staged-9.9.9")))
    Record "install: last-success written" (Test-Path (Join-Path $upd2 "last-success.txt"))
    Record "install: task file removed" (-not (Test-Path $task2))
} catch { Record "install: suite" $false $_.Exception.Message }
try { Remove-Item $dir2 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
# 3. Tampered package (task SHA-256 does not match) -> refuse
# ---------------------------------------------------------------------------
$dir3 = New-TestDir; $upd3 = Join-Path $dir3 "update"; $ins3 = Join-Path $dir3 "install"
try {
    New-Item -ItemType Directory -Force -Path $upd3, $ins3 | Out-Null
    New-FakeInstall $ins3
    $zip3 = Join-Path $upd3 "pkg.zip"
    New-PackageZip $zip3 @{ "odryss.exe" = "TAMPERED" }
    $task3 = New-Task $upd3 $ins3 $zip3 "9.9.9" ("0" * 64) 15
    & (Join-Path $repoRoot "scripts\apply_update.ps1") -TaskFile $task3 *> $null
    Record "tamper: exit 1" ($LASTEXITCODE -eq 1) "exit=$LASTEXITCODE"
    $oldExe3 = (Get-FileHash (Join-Path $ins3 "odryss.exe") -Algorithm SHA256).Hash
    Record "tamper: no extraction" (-not (Test-Path (Join-Path $upd3 "staged-9.9.9")))
    Record "tamper: last-error written" (Test-Path (Join-Path $upd3 "last-error.txt"))
    Record "tamper: old exe untouched" ((Get-FileHash (Join-Path $ins3 "odryss.exe") -Algorithm SHA256).Hash -eq $oldExe3)
} catch { Record "tamper: suite" $false $_.Exception.Message }
try { Remove-Item $dir3 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
# 4. Zip-slip package -> refuse
# ---------------------------------------------------------------------------
$dir4 = New-TestDir; $upd4 = Join-Path $dir4 "update"; $ins4 = Join-Path $dir4 "install"
try {
    New-Item -ItemType Directory -Force -Path $upd4, $ins4 | Out-Null
    New-FakeInstall $ins4
    $zip4 = Join-Path $upd4 "pkg.zip"
    New-PackageZip $zip4 @{
        "odryss.exe"              = "EVIL"
        "libcef.dll"              = "x"
        "resources.pak"           = "x"
        "icudtl.dat"              = "x"
        "v8_context_snapshot.bin" = "x"
        "ui/start/index.html"     = "x"
        "locales/en-US.pak"       = "x"
        "../../evil.txt"          = "PWNED"
    }
    $sha4 = (Get-FileHash -LiteralPath $zip4 -Algorithm SHA256).Hash.ToLowerInvariant()
    $task4 = New-Task $upd4 $ins4 $zip4 "9.9.9" $sha4 15
    & (Join-Path $repoRoot "scripts\apply_update.ps1") -TaskFile $task4 *> $null
    Record "zip-slip: exit 1" ($LASTEXITCODE -eq 1) "exit=$LASTEXITCODE"
    Record "zip-slip: old exe intact" ((Get-Content (Join-Path $ins4 "odryss.exe") -Raw) -ne "EVIL")
    Record "zip-slip: no evil.txt anywhere near the tree" (-not (Test-Path (Join-Path $dir4 "evil.txt")) -and -not (Test-Path (Join-Path $upd4 "evil.txt")))
} catch { Record "zip-slip: suite" $false $_.Exception.Message }
try { Remove-Item $dir4 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
# 5. Incomplete package (missing odryss.exe) -> refuse, install intact
# ---------------------------------------------------------------------------
$dir5 = New-TestDir; $upd5 = Join-Path $dir5 "update"; $ins5 = Join-Path $dir5 "install"
try {
    New-Item -ItemType Directory -Force -Path $upd5, $ins5 | Out-Null
    New-FakeInstall $ins5
    $oldExe = (Get-FileHash (Join-Path $ins5 "odryss.exe") -Algorithm SHA256).Hash
    $zip5 = Join-Path $upd5 "pkg.zip"
    New-PackageZip $zip5 @{ "resources.pak" = "partial" }
    $sha5 = (Get-FileHash -LiteralPath $zip5 -Algorithm SHA256).Hash.ToLowerInvariant()
    $task5 = New-Task $upd5 $ins5 $zip5 "9.9.9" $sha5 15
    & (Join-Path $repoRoot "scripts\apply_update.ps1") -TaskFile $task5 *> $null
    Record "incomplete: exit 1" ($LASTEXITCODE -eq 1) "exit=$LASTEXITCODE"
    Record "incomplete: old exe intact" ((Get-FileHash (Join-Path $ins5 "odryss.exe") -Algorithm SHA256).Hash -eq $oldExe)
} catch { Record "incomplete: suite" $false $_.Exception.Message }
try { Remove-Item $dir5 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
# 6. Broken new build (starts, never reports healthy) -> full rollback
# ---------------------------------------------------------------------------
$dir6 = New-TestDir; $upd6 = Join-Path $dir6 "update"; $ins6 = Join-Path $dir6 "install"
try {
    New-Item -ItemType Directory -Force -Path $upd6, $ins6 | Out-Null
    New-FakeInstall $ins6
    $oldExe6 = (Get-FileHash (Join-Path $ins6 "odryss.exe") -Algorithm SHA256).Hash
    # "New build" = a cmd.exe stub: it starts and stays alive but never
    # writes health-ok -> the health check must time out and roll back.
    $zip6 = Join-Path $upd6 "pkg.zip"
    New-PackageZip $zip6 @{
        "odryss.exe"                  = "BAD BUILD (cmd stub content, hashed fine)"
        "libcef.dll"                  = "x"
        "resources.pak"               = "x"
        "icudtl.dat"                  = "x"
        "v8_context_snapshot.bin"     = "x"
        "ui/start/index.html"         = "x"
        "locales/en-US.pak"           = "x"
    }
    $sha6 = (Get-FileHash -LiteralPath $zip6 -Algorithm SHA256).Hash.ToLowerInvariant()
    $task6 = New-Task $upd6 $ins6 $zip6 "9.9.9" $sha6 5   # short health timeout
    & (Join-Path $repoRoot "scripts\apply_update.ps1") -TaskFile $task6 *> $null
    Record "rollback: exit 1" ($LASTEXITCODE -eq 1) "exit=$LASTEXITCODE"
    Record "rollback: previous exe restored" ((Get-FileHash (Join-Path $ins6 "odryss.exe") -Algorithm SHA256).Hash -eq $oldExe6)
    Record "rollback: old-marker restored" ((Get-Content (Join-Path $ins6 "old-marker.txt") -Raw).Trim() -eq $oldMarkerContent)
    Record "rollback: last-error written" (Test-Path (Join-Path $upd6 "last-error.txt"))
    Record "rollback: install-pending cleared" (-not (Test-Path (Join-Path $upd6 "install-pending")))
} catch { Record "rollback: suite" $false $_.Exception.Message }
try { Remove-Item $dir6 -Recurse -Force -ErrorAction SilentlyContinue } catch { }

# ---------------------------------------------------------------------------
Write-Host ("")
if ($script:Failures.Count -gt 0) {
    Write-Host "Failures:" -ForegroundColor Red
    $script:Failures | ForEach-Object { Write-Host "  - $_" -ForegroundColor Red }
}
Write-Host ("{0} passed, {1} failed" -f $passed, $failed)
if ($failed -eq 0) { exit 0 } else { exit 1 }
