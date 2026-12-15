# ============================================================================
# ODRYSS bootstrap test suite.
#
# Automated tests for the download / validation / extraction / install
# pipeline (fetch_cef.ps1 + bootstrap-common.psm1) using a local failure-
# injection HTTP server. No real network required (except -IncludeRealCdn).
#
# Runs on Windows PowerShell 5.1+ and PowerShell 7+ (Linux/CI).
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts\tests\run-download-tests.ps1
#   pwsh  -File scripts\tests\run-download-tests.ps1 [-IncludeRealCdn]
#
# Exit code 0 = all tests passed.
# ============================================================================
param(
    [switch]$IncludeRealCdn
)

$ErrorActionPreference = "Continue"
$repoRoot = (Resolve-Path (Join-Path (Join-Path $PSScriptRoot "..") "..")).Path
$pwshExe = (Get-Process -Id $PID).Path
$modulePath = Join-Path $repoRoot "scripts/common/bootstrap-common.psm1"
$fetchCef = Join-Path $repoRoot "scripts/fetch_cef.ps1"
$fetchDeps = Join-Path $repoRoot "scripts/fetch_deps.ps1"
Import-Module $modulePath -Force -DisableNameChecking
Set-OdryssQuiet $true

$script:PassCount = 0
$script:FailCount = 0
$script:FailedTests = @()
$script:CurrentServer = $null
$script:ServerLog = $null
$script:LogOffset = 0

function Assert([bool]$condition, [string]$testId, [string]$message, [string]$detail = "") {
    if ($condition) {
        $script:PassCount++
        Write-Host "  [PASS] $testId - $message" -ForegroundColor Green
    } else {
        $script:FailCount++
        $script:FailedTests += "$testId - $message"
        Write-Host "  [FAIL] $testId - $message" -ForegroundColor Red
        if ($detail) { Write-Host "         $detail" -ForegroundColor DarkYellow }
    }
}

function New-TestRoot {
    $root = Join-Path ([System.IO.Path]::GetTempPath()) ("odryss-test-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $root | Out-Null
    return $root
}

function Start-TestServer([string]$serveDir) {
    $readyFile = Join-Path $serveDir ".ready"
    $logFile = Join-Path $serveDir ".server.log"
    if (Test-Path $readyFile) { Remove-Item $readyFile -Force }
    if (Test-Path $logFile) { Remove-Item $logFile -Force }
    $job = Start-Job -FilePath (Join-Path $PSScriptRoot "_testserver.ps1") `
        -ArgumentList @($serveDir, $readyFile, $logFile)
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path $readyFile) {
            $port = [int](Get-Content $readyFile -Raw).Trim()
            return [pscustomobject]@{ Job = $job; Port = $port; LogFile = $logFile }
        }
        Start-Sleep -Milliseconds 200
    }
    throw "test server did not become ready in time"
}

function Stop-TestServer {
    if ($script:CurrentServer) {
        try { Stop-Job $script:CurrentServer.Job -ErrorAction SilentlyContinue } catch { }
        try { Remove-Job $script:CurrentServer.Job -Force -ErrorAction SilentlyContinue } catch { }
        # On Linux pwsh, job child processes can survive Remove-Job - kill
        # any leftover listener so it cannot interfere with later runs.
        if (-not (Test-OdryssWindows)) {
            try { & pkill -f "_testserver.ps1" 2>$null } catch { }
        }
        $script:CurrentServer = $null
    }
}

function Get-ServerLogSlice {
    if (-not (Test-Path $script:ServerLog)) { return @() }
    $all = @(Get-Content $script:ServerLog -ErrorAction SilentlyContinue)
    return @($all | Select-Object -Skip $script:LogOffset)
}

function Mark-ServerLog {
    if ($script:ServerLog -and (Test-Path $script:ServerLog)) {
        $script:LogOffset = @(Get-Content $script:ServerLog -ErrorAction SilentlyContinue).Count
    }
}

function Invoke-FetchCef {
    param([string[]]$Arguments)
    Mark-ServerLog
    $out = & $pwshExe -NoProfile -ExecutionPolicy Bypass -File $fetchCef @Arguments 2>&1 | Out-String
    return [pscustomobject]@{ ExitCode = $LASTEXITCODE; Output = $out }
}

# ---------------------------------------------------------------------------
# Fixture builders
# ---------------------------------------------------------------------------
function New-PeStub([string]$path, [string]$machine) {
    $bytes = New-Object byte[] 512
    $bytes[0] = 0x4D; $bytes[1] = 0x5A                       # "MZ"
    $lfanew = 0x40
    $lfBytes = [BitConverter]::GetBytes([int]$lfanew)
    [Array]::Copy($lfBytes, 0, $bytes, 0x3C, 4)
    $bytes[0x40] = 0x50; $bytes[0x41] = 0x45; $bytes[0x42] = 0; $bytes[0x43] = 0  # "PE\0\0"
    $code = 0
    switch ($machine) {
        "x64"   { $code = 0x8664 }
        "x86"   { $code = 0x014C }
        "arm64" { $code = 0xAA64 }
        default { $code = 0 }
    }
    if ($code -ne 0) {
        $mBytes = [BitConverter]::GetBytes([uint16]$code)
        [Array]::Copy($mBytes, 0, $bytes, 0x44, 2)
    }
    [System.IO.File]::WriteAllBytes($path, $bytes)
}

function New-FakeCefTree {
    # Returns the distribution directory path.
    param(
        [string]$Parent,
        [string]$DistName,
        [switch]$OmitImportLib,
        [switch]$OmitSandboxLib,
        [string]$Platform = "windows64",
        [string]$Marker = "v1"
    )
    $dist = Join-Path $Parent $DistName
    New-Item -ItemType Directory -Force -Path (Join-Path $dist "cmake") | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $dist "include") | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $dist "Release") | Out-Null
    Set-Content -Path (Join-Path $dist "cmake/FindCEF.cmake") -Value "# stub FindCEF for tests" -Encoding ASCII
    Set-Content -Path (Join-Path $dist "include/cef_app.h") -Value "// stub header" -Encoding ASCII
    New-PeStub (Join-Path $dist "Release/libcef.dll") "x64"
    if (-not $OmitImportLib) { Set-Content -Path (Join-Path $dist "Release/libcef.lib") -Value "stub lib" -Encoding ASCII }
    if (-not $OmitSandboxLib) {
        # Matches the real CEF 158 layout (sandbox comes via bootstrap.exe).
        Set-Content -Path (Join-Path $dist "Release/chrome_elf.dll") -Value "stub elf" -Encoding ASCII
        Set-Content -Path (Join-Path $dist "Release/bootstrap.exe") -Value "stub bootstrap" -Encoding ASCII
    }
    Set-Content -Path (Join-Path $dist "Release/odryss-marker.txt") -Value $Marker -Encoding ASCII
    Set-Content -Path (Join-Path $dist "README.txt") -Value "CEF Version: 158.0.7`nChromium Version: 158.0.8127.108`nPlatform: $Platform`n" -Encoding ASCII
    return $dist
}

function New-TarBz2([string]$treeParent, [string]$outFile) {
    $tar = Resolve-OdryssTar
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $tar -cjf $outFile -C $treeParent .
    $rc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($rc -ne 0) { throw "failed to create test archive ($outFile), tar exit $rc" }
    return $outFile
}

function Get-Marker([string]$cefRoot) {
    return (Get-Content (Join-Path $cefRoot "Release/odryss-marker.txt") -Raw).Trim()
}

# ---------------------------------------------------------------------------
# Shared server fixtures (one server serves the whole suite)
# ---------------------------------------------------------------------------
$serveDir = New-TestRoot
$goodTreeParent = Join-Path $serveDir "_build-good"
New-Item -ItemType Directory -Force -Path $goodTreeParent | Out-Null
New-FakeCefTree -Parent $goodTreeParent -DistName "cef_binary_158.0.7+g8900448+chromium-158.0.8127.108_windows64" -Marker "v1" | Out-Null
New-TarBz2 $goodTreeParent (Join-Path $serveDir "cef.tar.bz2") | Out-Null

$v2Parent = Join-Path $serveDir "_build-v2"
New-Item -ItemType Directory -Force -Path $v2Parent | Out-Null
New-FakeCefTree -Parent $v2Parent -DistName "cef_binary_158.0.7+g8900448+chromium-158.0.8127.108_windows64" -Marker "v2" | Out-Null
New-TarBz2 $v2Parent (Join-Path $serveDir "v2.tar.bz2") | Out-Null

$badParent = Join-Path $serveDir "_build-bad"
New-Item -ItemType Directory -Force -Path $badParent | Out-Null
New-FakeCefTree -Parent $badParent -DistName "cef_binary_test-bad_windows64" -Marker "bad" -OmitImportLib | Out-Null
New-TarBz2 $badParent (Join-Path $serveDir "bad.tar.bz2") | Out-Null

# Corrupt archive: valid bz2 magic, corrupted payload, same archive otherwise.
$goodArchive = Get-Item (Join-Path $serveDir "cef.tar.bz2")
$corruptBytes = [System.IO.File]::ReadAllBytes($goodArchive.FullName)
$corruptBytes[($corruptBytes.Length / 2)] = 0x00
$corruptBytes[($corruptBytes.Length / 2) + 1] = 0xFF
[System.IO.File]::WriteAllBytes((Join-Path $serveDir "corrupt.tar.bz2"), $corruptBytes)

# SQLite fixtures for fetch_deps test
$html = "<html><body><a href='/2026/sqlite-amalgamation-3450100.zip'>sqlite-amalgamation-3450100.zip</a></body></html>"
Set-Content -Path (Join-Path $serveDir "download.html") -Value $html -Encoding ASCII
$sqliteParent = Join-Path $serveDir "_build-sqlite"
New-Item -ItemType Directory -Force -Path $sqliteParent | Out-Null
Set-Content -Path (Join-Path $sqliteParent "sqlite3.c") -Value "#include <stdio.h> // stub amalgamation" -Encoding ASCII
Set-Content -Path (Join-Path $sqliteParent "sqlite3.h") -Value "// stub sqlite header" -Encoding ASCII
Set-Content -Path (Join-Path $sqliteParent "sqlite3ext.h") -Value "// stub" -Encoding ASCII
Compress-Archive -Path (Join-Path $sqliteParent "sqlite3.c"), (Join-Path $sqliteParent "sqlite3.h"), (Join-Path $sqliteParent "sqlite3ext.h") `
    -DestinationPath (Join-Path $serveDir "sqlite-amalgamation-3450100.zip") -Force

try {
    $script:CurrentServer = Start-TestServer $serveDir
    $script:ServerLog = $script:CurrentServer.LogFile
    $base = "http://127.0.0.1:$($script:CurrentServer.Port)"
    Write-Host ("ODRYSS bootstrap tests - server on port {0}" -f $script:CurrentServer.Port)
    Write-Host ""

    # -----------------------------------------------------------------------
    # T01 - PowerShell syntax of every script
    # -----------------------------------------------------------------------
    $badFiles = @()
    $allScripts = @(Get-ChildItem (Join-Path $repoRoot "scripts") -Recurse -Include "*.ps1", "*.psm1" -File)
    foreach ($f in $allScripts) {
        $tokens = $null; $errors = $null
        [void][System.Management.Automation.Language.Parser]::ParseFile($f.FullName, [ref]$tokens, [ref]$errors)
        if ($errors -and $errors.Count -gt 0) {
            $badFiles += "$($f.Name): $($errors[0].Message)"
        }
    }
    Assert ($badFiles.Count -eq 0) "T01" "all $($allScripts.Count) PowerShell files parse without syntax errors" ($badFiles -join "; ")

    # -----------------------------------------------------------------------
    # T02 - happy path (Net method)
    # -----------------------------------------------------------------------
    $t2 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t2 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2")
    Assert ($r.ExitCode -eq 0) "T02a" "happy-path download exits 0" ($r.Output | Select-Object -First 1)
    Assert (Test-Path (Join-Path $t2 "third_party/cef/cmake/FindCEF.cmake")) "T02b" "CEF installed (FindCEF.cmake present)"
    Assert ((Get-Marker (Join-Path $t2 "third_party/cef")) -eq "v1") "T02c" "installed content matches v1 archive"
    Assert ($r.Output -match "downloaded via 'Net'") "T02d" "reported download method is Net"
    Assert ($r.Output -match "archive integrity verified") "T02e" "integrity check ran and passed"
    # (staging leftovers are checked on the filesystem in T02g)
    $stages = @(Get-ChildItem (Join-Path $t2 "third_party") -Filter ".cef-stage-*" -ErrorAction SilentlyContinue)
    Assert ($stages.Count -eq 0) "T02g" "staging directory cleaned up"
    # Second run without -Force must skip (no re-download)
    $r2 = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t2 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", "-MinArchiveSize", "1")
    Assert ($r2.ExitCode -eq 0 -and $r2.Output -match "already installed") "T02h" "existing valid install is detected and kept"
    Remove-Item $t2 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T03 - interrupted download then verified Range resume
    # -----------------------------------------------------------------------
    $t3 = New-TestRoot
    $fullSize = (Get-Item (Join-Path $serveDir "cef.tar.bz2")).Length
    $r1 = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t3 "third_party"), "-Methods", "Net", "-CefUrl", "$base/dropafter/cef.tar.bz2?bytes=100", `
                            "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "1", "-Version", "test3")
    Assert ($r1.ExitCode -ne 0) "T03a" "interrupted download fails (exit != 0)"
    $partPath = Join-Path $t3 "third_party/cache/cef_binary_test3_windows64_minimal.tar.bz2.part"
    Assert (Test-Path $partPath) "T03b" "partial download preserved as .part for recovery"
    if (Test-Path $partPath) {
        Assert ((Get-Item $partPath).Length -eq 100) "T03c" "partial file has exactly the bytes received before the drop"
    }
    $r2 = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t3 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", `
                            "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "test3")
    Assert ($r2.ExitCode -eq 0) "T03d" "retry after interruption succeeds (resume)"
    if (Test-Path $partPath) {
        Assert ($false) "T03e" "no stale .part remains after success"
    } else {
        Assert ($true) "T03e" "no stale .part remains after success"
    }
    $finalArchive = Join-Path $t3 "third_party/cache/cef_binary_test3_windows64_minimal.tar.bz2"
    Assert ((Test-Path $finalArchive) -and (Get-Item $finalArchive).Length -eq $fullSize) "T03f" "resumed archive has exactly the server size (no double-append)"
    $log = (Get-ServerLogSlice | Where-Object { $_ -match "Range=bytes=100- -> 206" })
    Assert ($log.Count -ge 1) "T03g" "server received a validated Range resume request (HTTP 206)"
    Assert ($r2.Output -match "resumed from") "T03h" "download summary reports the resume"
    Remove-Item $t3 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T04 - server without Range support restarts from scratch (never appends)
    # -----------------------------------------------------------------------
    $t4 = New-TestRoot
    $partDir = Join-Path $t4 "third_party/cache"
    New-Item -ItemType Directory -Force -Path $partDir | Out-Null
    $src = [System.IO.File]::ReadAllBytes((Join-Path $serveDir "cef.tar.bz2"))
    $partial = New-Object byte[] 150
    [Array]::Copy($src, 0, $partial, 0, 150)
    [System.IO.File]::WriteAllBytes((Join-Path $partDir "cef_binary_test4_windows64_minimal.tar.bz2.part"), $partial)
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t4 "third_party"), "-Methods", "Net", "-CefUrl", "$base/noranges/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "test4")
    Assert ($r.ExitCode -eq 0) "T04a" "download from a no-Range server succeeds"
    $finalArchive = Join-Path $partDir "cef_binary_test4_windows64_minimal.tar.bz2"
    Assert ((Test-Path $finalArchive) -and (Get-Item $finalArchive).Length -eq $src.Length) "T04b" "final file equals the server file byte-for-byte size"
    $log = (Get-ServerLogSlice | Where-Object { $_ -match "/noranges/cef.tar.bz2.*-> 200" })
    Assert ($log.Count -ge 1) "T04c" "server served a full 200 response (no corrupt append)"
    Remove-Item $t4 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T05 - truncated archive on disk becomes a resume base
    # -----------------------------------------------------------------------
    $t5 = New-TestRoot
    $cacheDir = Join-Path $t5 "third_party/cache"
    New-Item -ItemType Directory -Force -Path $cacheDir | Out-Null
    $src = [System.IO.File]::ReadAllBytes((Join-Path $serveDir "cef.tar.bz2"))
    $truncated = New-Object byte[] ($src.Length - 100)
    [Array]::Copy($src, 0, $truncated, 0, $truncated.Length)
    [System.IO.File]::WriteAllBytes((Join-Path $cacheDir "cef_binary_test5_windows64_minimal.tar.bz2"), $truncated)
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t5 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "test5")
    Assert ($r.ExitCode -eq 0) "T05a" "truncated archive is converted to a resume base and completed"
    $finalArchive = Join-Path $cacheDir "cef_binary_test5_windows64_minimal.tar.bz2"
    Assert ((Test-Path $finalArchive) -and (Get-Item $finalArchive).Length -eq $src.Length) "T05b" "resumed archive has the exact server size"
    Remove-Item $t5 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T06 - corrupt archive is rejected (integrity check) and quarantined
    # -----------------------------------------------------------------------
    $t6 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t6 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/corrupt.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "test6")
    Assert ($r.ExitCode -ne 0) "T06a" "corrupt archive is rejected (exit != 0)"
    Assert ($r.Output -match "corrupt or truncated") "T06b" "rejection explains the integrity failure"
    $quarantine = @(Get-ChildItem (Join-Path $t6 "third_party/cache") -Filter "*.invalid-*" -ErrorAction SilentlyContinue)
    Assert ($quarantine.Count -eq 1) "T06c" "invalid archive quarantined (not deleted, not installed)"
    Assert (-not (Test-Path (Join-Path $t6 "third_party/cef"))) "T06d" "no install happened from the corrupt archive"
    Remove-Item $t6 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T07 - failing download preserves an existing valid install
    # -----------------------------------------------------------------------
    $t7 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t7 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "pre1")
    Assert ($r.ExitCode -eq 0) "T07a" "phase A: valid install created"
    $cefRoot = Join-Path $t7 "third_party/cef"
    $markerBefore = Get-Marker $cefRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t7 "third_party"), "-Methods", "Net", "-CefUrl", "$base/404/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "1", "-Version", "pre2", "-Force")
    Assert ($r.ExitCode -ne 0) "T07b" "phase B: download failure reported"
    Assert ($r.Output -match "Recovery options") "T07c" "failure output contains recovery instructions"
    Assert ((Get-Marker $cefRoot) -eq $markerBefore) "T07d" "existing valid install untouched after failure"
    Assert (Test-Path (Join-Path $cefRoot "Release/libcef.dll")) "T07e" "install still complete after failure"
    Remove-Item $t7 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T08 - structurally invalid distribution fails validation pre-install
    # -----------------------------------------------------------------------
    $t8 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t8 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/bad.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "test-bad")
    Assert ($r.ExitCode -ne 0) "T08a" "archive without libcef.lib fails validation"
    Assert ($r.Output -match "missing required file") "T08b" "validation names the missing file"
    Assert (-not (Test-Path (Join-Path $t8 "third_party/cef"))) "T08c" "nothing was installed"
    $stages = @(Get-ChildItem (Join-Path $t8 "third_party") -Filter ".cef-stage-*" -ErrorAction SilentlyContinue)
    Assert ($stages.Count -eq 0) "T08d" "staging directory cleaned up after validation failure"
    Remove-Item $t8 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T09 - -Force replaces a valid install (backup, validate, remove backup)
    # -----------------------------------------------------------------------
    $t9 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t9 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "pre1")
    Assert ($r.ExitCode -eq 0) "T09a" "phase A: v1 installed"
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t9 "third_party"), "-Methods", "Net", "-CefUrl", "$base/good/v2.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2", "-Version", "pre2", "-Force")
    Assert ($r.ExitCode -eq 0) "T09b" "phase B: forced re-install with new archive succeeds"
    Assert ((Get-Marker (Join-Path $t9 "third_party/cef")) -eq "v2") "T09c" "new distribution content installed"
    $oldBackups = @(Get-ChildItem (Join-Path $t9 "third_party") -Filter "cef.old-*" -ErrorAction SilentlyContinue)
    Assert ($oldBackups.Count -eq 0) "T09d" "previous installation backup removed after success"
    Remove-Item $t9 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T10 - PE machine detection (never installs a non-x64 distribution)
    # -----------------------------------------------------------------------
    $t10 = New-TestRoot
    $stub64 = Join-Path $t10 "stub64.dll"; New-PeStub $stub64 "x64"
    $stub86 = Join-Path $t10 "stub86.dll"; New-PeStub $stub86 "x86"
    $junk = Join-Path $t10 "junk.dll"; Set-Content $junk -Value "not a pe file" -Encoding ASCII
    Assert ((Get-OdryssPeMachine $stub64) -eq "x64") "T10a" "PE stub with x64 machine code detected"
    Assert ((Get-OdryssPeMachine $stub86) -eq "x86") "T10b" "PE stub with x86 machine code detected"
    Assert ((Get-OdryssPeMachine $junk) -eq "") "T10c" "non-PE file yields empty machine"
    $x86Parent = Join-Path $t10 "_build-x86"
    New-Item -ItemType Directory -Force -Path $x86Parent | Out-Null
    $x86Dist = New-FakeCefTree -Parent $x86Parent -DistName "cef_binary_x86_windows32" -Marker "x86" -Platform "windows32"
    New-PeStub (Join-Path $x86Dist "Release/libcef.dll") "x86"
    $check = Test-OdryssCefDirectory -CefDir $x86Dist -RequireWindows
    Assert (-not $check.Valid) "T10d" "windows32 distribution fails RequireWindows validation"
    Assert ($check.Reason -match "not a Windows x64 binary") "T10e" "validation explains the architecture mismatch"
    Remove-Item $t10 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T11 - curl method works (and stderr no longer kills the pipeline)
    # -----------------------------------------------------------------------
    $t11 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t11 "third_party"), "-Methods", "Curl", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2")
    Assert ($r.ExitCode -eq 0) "T11a" "curl-only download succeeds"
    Assert ($r.Output -match "download method: curl") "T11b" "reported download method is curl"
    Remove-Item $t11 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T12 - Invoke-WebRequest method works
    # -----------------------------------------------------------------------
    $t12 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t12 "third_party"), "-Methods", "Iwr", "-CefUrl", "$base/good/cef.tar.bz2", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "2")
    Assert ($r.ExitCode -eq 0) "T12a" "Invoke-WebRequest-only download succeeds"
    Assert ($r.Output -match "Invoke-WebRequest") "T12b" "reported download method is Iwr"
    Remove-Item $t12 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T13 - method fallback: Net fails mid-body, Curl recovers (with resume)
    # -----------------------------------------------------------------------
    $t13 = New-TestRoot
    $r = Invoke-FetchCef @("-ThirdPartyRoot", (Join-Path $t13 "third_party"), "-Methods", "Net,Curl", "-CefUrl", "$base/flaky/cef.tar.bz2?failfirst=1", `
                           "-MinArchiveSize", "1", "-MaxAttemptsPerMethod", "1", "-Version", "test13")
    Assert ($r.ExitCode -eq 0) "T13a" "fallback chain recovers when the first method fails mid-download" ($r.Output)
    Assert ($r.Output -match "download method: curl") "T13b" "second method (curl) was used after Net failed"
    Assert ((Get-Marker (Join-Path $t13 "third_party/cef")) -eq "v1") "T13c" "final install is valid after fallback"
    Remove-Item $t13 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T14 - If-Range/ETag: mismatched entity forces full restart, matching
    #       entity resumes (RFC 7233 - guards against changed remote files)
    # -----------------------------------------------------------------------
    $fullSize = (Get-Item (Join-Path $serveDir "cef.tar.bz2")).Length
    $part14 = Join-Path ([System.IO.Path]::GetTempPath()) ("odryss-part-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 6) + ".part")
    $src = [System.IO.File]::ReadAllBytes((Join-Path $serveDir "cef.tar.bz2"))
    $partial = New-Object byte[] 100
    [Array]::Copy($src, 0, $partial, 0, 100)
    [System.IO.File]::WriteAllBytes($part14, $partial)

    Mark-ServerLog
    $r = Invoke-OdryssNetDownload -Url "$base/changedetag/cef.tar.bz2" -PartPath $part14 `
        -ServerSize $fullSize -ServerETag '"odryss-test-etag-v1"' -ServerAcceptRanges $true -MaxAttempts 1
    Assert ((Get-Item $part14).Length -eq $fullSize) "T14a" "If-Range mismatch restarts the download from scratch"
    Assert ($r.ResumedFrom -eq 0) "T14b" "mismatched resume reports ResumedFrom=0 (nothing appended)"
    $log = (Get-ServerLogSlice | Where-Object { $_ -match "Range=bytes=100- -> 200" })
    Assert ($log.Count -ge 1) "T14c" "server answered the stale range request with a full 200"

    $partial2 = New-Object byte[] 100
    [Array]::Copy($src, 0, $partial2, 0, 100)
    [System.IO.File]::WriteAllBytes($part14, $partial2)
    Mark-ServerLog
    $r = Invoke-OdryssNetDownload -Url "$base/good/cef.tar.bz2" -PartPath $part14 `
        -ServerSize $fullSize -ServerETag '"odryss-test-etag-v1"' -ServerAcceptRanges $true -MaxAttempts 1
    Assert ($r.ResumedFrom -eq 100) "T14d" "matching If-Range resumes from byte 100"
    Assert ((Get-Item $part14).Length -eq $fullSize) "T14e" "matching resume completes the file exactly"
    Remove-Item $part14 -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T15 - Visual Studio generator mapping (VS 2026 support)
    # -----------------------------------------------------------------------
    Assert ((Get-OdryssVsGeneratorName 18) -eq "Visual Studio 18 2026") "T15a" "VS major 18 maps to the 'Visual Studio 18 2026' generator"
    Assert ((Get-OdryssVsGeneratorName 17) -eq "Visual Studio 17 2022") "T15b" "VS major 17 maps to the 'Visual Studio 17 2022' generator"
    Assert ($null -eq (Get-OdryssVsGeneratorName 16)) "T15c" "VS major 16 has no supported generator mapping"
    Assert ((Get-OdryssVsProductName 18) -eq "Visual Studio 2026") "T15d" "VS major 18 is named Visual Studio 2026"

    # -----------------------------------------------------------------------
    # T16 - error classification
    # -----------------------------------------------------------------------
    $we = New-Object System.Net.WebException ("test", [System.Net.WebExceptionStatus]::ConnectFailure)
    $desc = Get-OdryssFailureDescription $we
    Assert ($desc -match "could not connect") "T16a" "ConnectFailure is classified with actionable text" $desc
    $ioex = New-Object System.IO.IOException "stream broke"
    $desc = Get-OdryssFailureDescription $ioex
    Assert ($desc -match "interrupted|corrupt") "T16b" "IOException is classified as an interrupted stream" $desc

    # -----------------------------------------------------------------------
    # T17 - fetch_deps SQLite flow via local server
    # -----------------------------------------------------------------------
    $t17 = New-TestRoot
    Mark-ServerLog
    $out = & $pwshExe -NoProfile -ExecutionPolicy Bypass -File $fetchDeps `
        -RepoRoot $t17 -SkipFilters -SkipUi `
        -AmalgamationUrl "$base/good/sqlite-amalgamation-3450100.zip" 2>&1 | Out-String
    $exit17 = $LASTEXITCODE
    Assert ($exit17 -eq 0) "T17a" "fetch_deps completes via local server" ($out)
    Assert (Test-Path (Join-Path $t17 "third_party/sqlite/sqlite3.c")) "T17b" "sqlite3.c installed"
    Assert (Test-Path (Join-Path $t17 "third_party/sqlite/sqlite3.h")) "T17c" "sqlite3.h installed"
    Assert ($out -notmatch "stage-") "T17d" "no sqlite staging dirs left over"
    Remove-Item $t17 -Recurse -Force -ErrorAction SilentlyContinue

    # -----------------------------------------------------------------------
    # T18 (optional) - real CDN probe
    # -----------------------------------------------------------------------
    if ($IncludeRealCdn) {
        $realUrl = "https://cef-builds.spotifycdn.com/cef_binary_158.0.7+g8900448+chromium-158.0.8127.108_windows64_minimal.tar.bz2"
        $info = Get-OdryssHttpFileInfo -Url $realUrl -ConnectTimeoutSec 30
        Assert ($null -ne $info) "T18a" "real CEF CDN HEAD request succeeded"
        if ($info) {
            Assert ($info.Length -gt 150MB) "T18b" "real CDN reports ~181 MB file" "size=$($info.Length)"
            Assert ($info.AcceptRanges) "T18c" "real CDN supports byte ranges (resume possible)"
            Assert ($info.ETag -ne "") "T18d" "real CDN provides an ETag (If-Range protection possible)"
        }
    }

    Write-Host ""
    Write-Host ("=" * 64)
    Write-Host ("Results: {0} passed, {1} failed" -f $script:PassCount, $script:FailCount)
    if ($script:FailCount -gt 0) {
        Write-Host "Failed tests:" -ForegroundColor Red
        foreach ($t in $script:FailedTests) { Write-Host "  - $t" -ForegroundColor Red }
    }
    Write-Host ("=" * 64)
} finally {
    Stop-TestServer
    try { Remove-Item $serveDir -Recurse -Force -ErrorAction SilentlyContinue } catch { }
}

if ($script:FailCount -gt 0) { exit 1 }
exit 0
