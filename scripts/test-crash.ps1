# ============================================================================
# ODRYSS - end-to-end crash handler + restore-after-crash test (Windows).
#
# Runs the REAL browser from build\Release against an isolated user directory
# (ODRYSS_USER_DIR) so your normal profile is never touched:
#
#   1. starts ODRYSS with ODRYSS_TEST_CRASH=<kind>; the browser deliberately
#      crashes ~5s after startup (after its window and session are up);
#   2. verifies logs\crash-pending.txt, logs\crash-<stamp>.dmp, the crash line
#      in logs\odryss.log and the leftover logs\session.running marker;
#   3. turns the "restore session" SETTING OFF in the isolated database (using
#      Python's sqlite3), then starts ODRYSS again: the stale running marker
#      must force a session restore anyway, log the recovery, and consume the
#      one-time crash notice for the chrome UI;
#   4. closes that window gracefully (WM_CLOSE), then verifies the browser
#      exited 0 and removed logs\session.running (clean-shutdown path).
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-crash.ps1
#   ... -Kind terminate      crash kind: access-violation | terminate | abort
#   ... -Keep                keep the work directory for inspection
#   ... -WorkDir <dir>       use a specific work directory
#
# Requires a prior build (scripts\build.ps1) and Python 3 on PATH for the
# sqlite3 settings edit.
# ============================================================================
param(
    [string]$Kind = "access-violation",
    [switch]$Keep,
    [string]$WorkDir = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$releaseDir = Join-Path $root "build\Release"
$exe = Join-Path $releaseDir "odryss.exe"
$dll = Join-Path $releaseDir "odryss.dll"

foreach ($p in @($exe, $dll)) {
    if (-not (Test-Path -LiteralPath $p)) {
        Write-Host "FAIL: missing $p - run scripts\build.ps1 first." -ForegroundColor Red
        exit 1
    }
}

$python = Get-Command python -ErrorAction SilentlyContinue
if (-not $python) {
    Write-Host "FAIL: python is required to edit the isolated settings database." -ForegroundColor Red
    exit 1
}

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class OdryssWin32 {
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    public static int CloseVisibleWindows(uint target) {
        int sent = 0;
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            uint pid;
            GetWindowThreadProcessId(h, out pid);
            if (pid == target && IsWindowVisible(h)) {
                PostMessage(h, 0x0010, IntPtr.Zero, IntPtr.Zero);
                sent++;
            }
            return true;
        }, IntPtr.Zero);
        return sent;
    }
}
"@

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

function Wait-ForExit($process, [int]$timeoutMs) {
    $deadline = (Get-Date).AddMilliseconds($timeoutMs)
    while ((Get-Date) -lt $deadline) {
        if ($process.HasExited) { return $true }
        Start-Sleep -Milliseconds 200
    }
    return $process.HasExited
}

function Wait-ForLogPattern([string]$path, [string]$pattern, [int]$timeoutMs) {
    $deadline = (Get-Date).AddMilliseconds($timeoutMs)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path -LiteralPath $path) {
            $text = Get-Content -LiteralPath $path -Raw -ErrorAction SilentlyContinue
            if ($text -and ($text -match $pattern)) { return $true }
        }
        Start-Sleep -Milliseconds 250
    }
    return $false
}

if (-not $WorkDir) {
    $WorkDir = Join-Path $env:TEMP ("odryss-crash-test-" + (Get-Date -Format "yyyyMMdd-HHmmss"))
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$WorkDir = (Resolve-Path -LiteralPath $WorkDir).Path
$userDir = Join-Path $WorkDir "userdir"
$logsDir = Join-Path $userDir "logs"
$logPath = Join-Path $logsDir "odryss.log"
$markerPath = Join-Path $logsDir "session.running"
$recordPath = Join-Path $logsDir "crash-pending.txt"
$dbPath = Join-Path $userDir "odryss.db"
New-Item -ItemType Directory -Force -Path $userDir | Out-Null

Write-Host ""
Write-Host "ODRYSS crash handler + restore-after-crash test" -ForegroundColor Cyan
Write-Host "  crash kind     : $Kind"
Write-Host "  work directory : $WorkDir"
Write-Host ""

$exitCode = 0
$p1 = $null
$p2 = $null

try {
    # -----------------------------------------------------------------------
    # 1. Deliberate crash in a fresh profile
    # -----------------------------------------------------------------------
    Write-Host "[1/4] Deliberate crash"
    $env:ODRYSS_USER_DIR = $userDir
    $env:ODRYSS_TEST_CRASH = $Kind
    $p1 = Start-Process -FilePath $exe -PassThru
    $exited = Wait-ForExit $p1 90000
    Check $exited "crashed browser process exited" ("(pid $($p1.Id))")

    $log1 = if (Test-Path -LiteralPath $logPath) { Get-Content -LiteralPath $logPath -Raw } else { "" }
    Check ($log1 -match 'startup: CEF initialized') "browser started and initialized CEF before crashing"
    Check ($log1 -match "test: triggering a '$([regex]::Escape($Kind))' crash") "test hook armed and fired"

    # -----------------------------------------------------------------------
    # 2. Crash artifacts
    # -----------------------------------------------------------------------
    Write-Host "[2/4] Crash artifacts"
    $record = if (Test-Path -LiteralPath $recordPath) { Get-Content -LiteralPath $recordPath -Raw } else { "" }
    Check ($record -match '(?m)^time=') "crash-pending.txt records a timestamp"
    Check ($record -match "(?m)^kind=" + [regex]::Escape($Kind)) "crash-pending.txt records kind=$Kind"
    if ($Kind -eq "access-violation") {
        Check ($record -match '(?m)^code=0xC0000005') "crash-pending.txt records the access-violation code" ("(" + ($record -split "`n" | Where-Object { $_ -match '^code=' }) + ")")
    }
    Check ($record -match '(?m)^address=\S+') "crash-pending.txt records a faulting address"
    $dumps = @(Get-ChildItem -LiteralPath $logsDir -Filter "crash-*.dmp" -ErrorAction SilentlyContinue)
    Check ($dumps.Count -ge 1 -and $dumps[0].Length -gt 10000) "minidump written" ("(" + $dumps.Count + " dump(s), " + $(if ($dumps.Count) { $dumps[0].Length } else { 0 }) + " bytes)")
    Check (Test-Path -LiteralPath $markerPath) "unclean-shutdown marker (session.running) left on disk"
    Check ($log1 -match 'ERROR crash:') "crash line appended to odryss.log"
    Check ($p1.HasExited -and $p1.ExitCode -ne 0) "process exit code is non-zero" ("(exit $($p1.ExitCode))")

    # -----------------------------------------------------------------------
    # 3. Restore-session setting OFF, then recover
    # -----------------------------------------------------------------------
    Write-Host "[3/4] Restore after crash (session.restore=0)"
    $env:ODRYSS_TEST_CRASH = ""
    Remove-Item Env:ODRYSS_TEST_CRASH -ErrorAction SilentlyContinue
    $pySet = @'
import sqlite3, sys
db = sqlite3.connect(sys.argv[1])
db.execute("INSERT INTO settings(key, value) VALUES('session.restore','0') "
           "ON CONFLICT(key) DO UPDATE SET value=excluded.value")
db.commit()
rows = db.execute("SELECT COUNT(*) FROM session_tabs").fetchone()[0]
value = db.execute("SELECT value FROM settings WHERE key='session.restore'").fetchone()
db.close()
print("restore=%s tabs=%d" % (value[0] if value else "?", rows))
'@
    $pyFile = Join-Path $WorkDir "set-restore-off.py"
    Set-Content -LiteralPath $pyFile -Value $pySet -Encoding UTF8
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $pyOut = & $python.Source $pyFile $dbPath 2>&1 | Out-String
    $pyCode = $LASTEXITCODE
    $ErrorActionPreference = $prev
    Check ($pyCode -eq 0 -and $pyOut -match 'restore=0') "isolated settings set session.restore=0" ("(" + $pyOut.Trim() + ")")
    $savedTabs = 0
    if ($pyOut -match 'tabs=(\d+)') { $savedTabs = [int]$matches[1] }
    Check ($savedTabs -ge 1) "crashed run persisted its open tab(s)" ("($savedTabs row(s) in session_tabs)")

    $logLenBefore = 0
    if (Test-Path -LiteralPath $logPath) { $logLenBefore = (Get-Item -LiteralPath $logPath).Length }
    $p2 = Start-Process -FilePath $exe -PassThru
    $painted = Wait-ForLogPattern $logPath 'startup: chrome UI painted' 60000
    $noticeLogged = Wait-ForLogPattern $logPath 'crash: recovery notice shown to the chrome UI' 30000
    $log2 = if (Test-Path -LiteralPath $logPath) { Get-Content -LiteralPath $logPath -Raw } else { "" }
    $newLog = $log2
    if ($logLenBefore -gt 0) { $newLog = $log2.Substring([Math]::Min($logLenBefore, $log2.Length)) }

    Check $painted "recovered browser opened its chrome UI"
    Check ($newLog -match 'previous run did not exit cleanly') "startup detects the unclean shutdown"
    $restoredCounts = [regex]::Matches($newLog, 'session restore -> (\d+) tab\(s\)')
    $restored = 0
    if ($restoredCounts.Count -gt 0) { $restored = [int]$restoredCounts[$restoredCounts.Count - 1].Groups[1].Value }
    Check ($restored -ge 1) "session restored even with session.restore=0" ("($restored tab(s))")
    Check $noticeLogged "one-time crash notice delivered to the chrome UI"

    # -----------------------------------------------------------------------
    # 4. Clean shutdown clears the marker
    # -----------------------------------------------------------------------
    Write-Host "[4/4] Clean shutdown"
    if ($p2 -and -not $p2.HasExited) {
        $sent = [OdryssWin32]::CloseVisibleWindows([uint32]$p2.Id)
        Check ($sent -ge 1) "posted WM_CLOSE to the browser window" ("($sent window(s))")
        $closed = Wait-ForExit $p2 60000
        Check $closed "browser exited after the window closed"
        if ($closed) {
            Check ($p2.ExitCode -eq 0) "clean exit code is 0" ("(exit $($p2.ExitCode))")
        }
        Check (-not (Test-Path -LiteralPath $markerPath)) "session.running removed on clean shutdown"
    } else {
        Check $false "recovered browser was still running for the clean-shutdown check"
    }
}
catch {
    $script:Fail++
    Write-Host ("  FAIL  unexpected error: " + $_.Exception.Message) -ForegroundColor Red
}
finally {
    foreach ($proc in @($p1, $p2)) {
        if ($proc -and -not $proc.HasExited) {
            try { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue } catch { }
        }
    }
    Remove-Item Env:ODRYSS_USER_DIR -ErrorAction SilentlyContinue
    Remove-Item Env:ODRYSS_TEST_CRASH -ErrorAction SilentlyContinue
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
    Write-Host ("CRASH TEST PASSED ({0} checks)" -f $script:Pass) -ForegroundColor Green
} else {
    Write-Host ("CRASH TEST FAILED ({0} passed, {1} failed)" -f $script:Pass, $script:Fail) -ForegroundColor Red
}
exit $exitCode
