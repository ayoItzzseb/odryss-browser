# ============================================================================
# ODRYSS - external update applier (run by the updater as a DETACHED process).
#
# Why this script exists: a running browser must never overwrite its own
# executable. The app stages a verified package, writes a task file, spawns
# THIS script detached, and exits. Only then does the swap happen.
#
# Sequence (every step is logged to apply-update.log):
#   1. Parse + validate the task file (paths, SHA-256 of the package).
#   2. Wait for the running ODRYSS process to exit (max 60s, then abort with
#      the system untouched - the user may have kept browsing).
#   3. Extract the package into a staging dir with per-entry path-traversal
#      checks and size caps (zip-slip protection).
#   4. Validate the staged layout (required binaries + UI files present).
#   5. Move the current install files into <updateDir>\backup-<stamp>.
#   6. Move the staged files into the install directory. Files that existed
#      before but are NOT part of the new package are restored afterwards
#      (nothing user-placed next to the browser is silently deleted).
#   7. Write <updateDir>\install-pending, relaunch odryss.exe.
#   8. Health check: the new build writes <updateDir>\health-ok after its
#      internal chrome UI main frame loads successfully. If it is not present
#      or the process dies within the timeout, fully roll back: kill the new
#      process, restore the backup, relaunch the previous build, and write
#      last-error.txt.
#   9. On success: delete backup + package + task file, write last-success.
#
# User data is NEVER touched: profiles, bookmarks, history, cookies and
# settings live in %LOCALAPPDATA%\ODRYSS, outside the install directory.
#
# Windows PowerShell 5.1 compatible. No native-command stderr traps: no
# native commands are called except Start-Process.
# ============================================================================
param(
    [Parameter(Mandatory = $true)][string]$TaskFile
)

$ErrorActionPreference = "Stop"

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------
$script:LogPath = ""
function Log([string]$level, [string]$message) {
    $line = "[{0}] [{1}] {2}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $level, $message
    try { Add-Content -LiteralPath $script:LogPath -Value $line -Encoding UTF8 } catch { }
    Write-Host $line
}
function Fail([string]$reason, [string]$updateDir) {
    Log "ERROR" "UPDATE FAILED: $reason"
    if ($updateDir) {
        try {
            $errFile = Join-Path $updateDir "last-error.txt"
            $stamp = (Get-Date -Format "yyyy-MM-dd HH:mm:ss")
            Add-Content -LiteralPath $errFile -Value ("[{0}] {1} (see apply-update.log)" -f $stamp, $reason) -Encoding UTF8
        } catch { }
    }
    exit 1
}

# ---------------------------------------------------------------------------
# 1. Task file
# ---------------------------------------------------------------------------
if (-not (Test-Path -LiteralPath $TaskFile)) {
    Write-Host "apply_update: task file not found: $TaskFile"
    exit 1
}
try {
    $task = Get-Content -LiteralPath $TaskFile -Raw -Encoding UTF8 | ConvertFrom-Json
} catch {
    Write-Host "apply_update: task file is not valid JSON: $($_.Exception.Message)"
    exit 1
}

$version      = [string]$task.version
$oldPid       = [int]$task.pid
$installDir   = [string]$task.installDir
$packagePath  = [string]$task.packagePath
$expectedSha  = ([string]$task.sha256).ToLowerInvariant()
$updateDir    = [string]$task.updateDir
$healthSec    = [int]$task.healthTimeoutSec
if ($healthSec -le 0 -or $healthSec -gt 600) { $healthSec = 120 }
$script:LogPath = [string]$task.logPath
if (-not $script:LogPath) { $script:LogPath = Join-Path $updateDir "apply-update.log" }

Log "INFO" "ODRYSS update applier started (version $version)"
Log "INFO" "installDir: $installDir"
Log "INFO" "package:    $packagePath"
Log "INFO" "updateDir:  $updateDir"

if (-not $version -or -not $installDir -or -not $packagePath -or -not $updateDir) {
    Fail "task file is missing required fields" $updateDir
}
if (-not (Test-Path -LiteralPath $installDir))  { Fail "install directory does not exist: $installDir" $updateDir }
if (-not (Test-Path -LiteralPath $packagePath)) { Fail "staged package does not exist: $packagePath" $updateDir }
if (-not (Test-Path -LiteralPath $updateDir))   { Fail "update directory does not exist: $updateDir" $updateDir }

# Path sanity: package and task must live inside the update directory.
try {
    $updFull  = (Resolve-Path -LiteralPath $updateDir).Path
    $pkgFull  = (Resolve-Path -LiteralPath $packagePath).Path
    if (-not $pkgFull.StartsWith($updFull, [System.StringComparison]::OrdinalIgnoreCase)) {
        Fail "package path is outside the update directory - refusing" $updateDir
    }
} catch {
    Fail "could not resolve update/package paths" $updateDir
}

# Package integrity: re-hash the staged package and compare with the task.
$actualHash = ""
try {
    $actualHash = (Get-FileHash -LiteralPath $packagePath -Algorithm SHA256).Hash.ToLowerInvariant()
} catch {
    Fail "could not hash the staged package: $($_.Exception.Message)" $updateDir
}
if ($expectedSha -and $actualHash -ne $expectedSha) {
    Fail "package SHA-256 mismatch (expected $expectedSha, got $actualHash) - refusing to install" $updateDir
}
Log "OK" "package hash verified ($actualHash)"

# ---------------------------------------------------------------------------
# 2. Wait for the browser process to exit
# ---------------------------------------------------------------------------
if ($oldPid -gt 0) {
    $deadline = (Get-Date).AddSeconds(60)
    while ((Get-Date) -lt $deadline) {
        $proc = Get-Process -Id $oldPid -ErrorAction SilentlyContinue
        if (-not $proc) { break }
        Start-Sleep -Milliseconds 800
    }
    $still = Get-Process -Id $oldPid -ErrorAction SilentlyContinue
    if ($still) {
        Log "WARN" "ODRYSS (pid $oldPid) is still running after 60s - aborting without changes; the staged update stays available."
        exit 0
    }
}
Log "OK" "browser process has exited"

# ---------------------------------------------------------------------------
# 3. Extract the package (zip-slip protected)
# ---------------------------------------------------------------------------
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$staging = Join-Path $updateDir ("staged-" + ($version -replace '[^A-Za-z0-9._-]', '_'))
if (Test-Path -LiteralPath $staging) {
    try { Remove-Item -LiteralPath $staging -Recurse -Force } catch {
        Fail "cannot clear the old staging directory: $($_.Exception.Message)" $updateDir
    }
}
New-Item -ItemType Directory -Force -Path $staging | Out-Null

$maxEntryBytes   = 1GB
$maxTotalBytes   = 2GB
$maxEntries      = 20000

try {
    $zip = [System.IO.Compression.ZipFile]::OpenRead($packagePath)
    try {
        if ($zip.Entries.Count -gt $maxEntries) {
            throw "package contains $($zip.Entries.Count) entries (limit $maxEntries)"
        }
        $totalUncompressed = [long]0
        foreach ($entry in $zip.Entries) {
            $name = $entry.FullName
            if (-not $name) { continue }
            # Normalize separators for the checks.
            $check = $name -replace '/', '\'
            if ($check -match '(^|[\\/])\.\.([\\/]|$)') { throw "unsafe zip entry (path traversal): '$name'" }
            if ($check -match '^[\\/]')                 { throw "unsafe zip entry (absolute path): '$name'" }
            if ($check -match '^[A-Za-z]:')             { throw "unsafe zip entry (drive path): '$name'" }
            if ($name -like '*:*' -and $check -notmatch '^[A-Za-z]:') { throw "unsafe zip entry (alternate stream): '$name'" }
            if ($entry.Name -eq "" -and $entry.Length -eq 0) { continue }  # pure directory entry
            $totalUncompressed += $entry.Length
            if ($totalUncompressed -gt $maxTotalBytes) { throw "package exceeds the total size limit" }
            if ($entry.Length -gt $maxEntryBytes)      { throw "zip entry '$name' exceeds the per-file size limit" }

            $dest = Join-Path $staging ($name -replace '/', '\')
            $destDir = Split-Path -Parent $dest
            if (-not (Test-Path -LiteralPath $destDir)) {
                New-Item -ItemType Directory -Force -Path $destDir | Out-Null
            }
            # Re-check the resolved destination is still inside staging.
            $destFull = [System.IO.Path]::GetFullPath($dest)
            if (-not $destFull.StartsWith([System.IO.Path]::GetFullPath($staging), [System.StringComparison]::OrdinalIgnoreCase)) {
                throw "unsafe zip entry resolved outside staging: '$name'"
            }
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destFull, $true)
        }
        Log "OK" "package extracted ($($zip.Entries.Count) entries, staging: $staging)"
    } finally {
        $zip.Dispose()
    }
} catch {
    Fail "package extraction rejected: $($_.Exception.Message)" $updateDir
}

# ---------------------------------------------------------------------------
# 4. Validate the staged layout
# ---------------------------------------------------------------------------
$required = @(
    "odryss.exe",
    "libcef.dll",
    "resources.pak",
    "icudtl.dat",
    "v8_context_snapshot.bin",
    "ui\start\index.html"
)
foreach ($rel in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $staging $rel))) {
        Fail "staged package is incomplete: missing $rel" $updateDir
    }
}
$localesDir = Join-Path $staging "locales"
if (-not (Test-Path -LiteralPath $localesDir) -or
    -not (Get-ChildItem -LiteralPath $localesDir -Filter "*.pak" -ErrorAction SilentlyContinue)) {
    Fail "staged package is incomplete: locales are missing" $updateDir
}
Log "OK" "staged layout validated (odryss.exe, CEF runtime, UI, locales present)"

# ---------------------------------------------------------------------------
# 5. Backup the current installation
# ---------------------------------------------------------------------------
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$backup = Join-Path $updateDir ("backup-" + $stamp)
New-Item -ItemType Directory -Force -Path $backup | Out-Null

$updFullForSkip = ""
try { $updFullForSkip = [System.IO.Path]::GetFullPath($updateDir).TrimEnd('\') } catch { }

$installChildren = Get-ChildItem -LiteralPath $installDir -Force -ErrorAction SilentlyContinue
$moved = 0
foreach ($item in $installChildren) {
    $itemFull = ""
    try { $itemFull = [System.IO.Path]::GetFullPath($item.FullName).TrimEnd('\') } catch { }
    if ($updFullForSkip -and $itemFull -eq $updFullForSkip) { continue }
    try {
        Move-Item -LiteralPath $item.FullName -Destination (Join-Path $backup $item.Name) -Force
        $moved++
    } catch {
        Fail "could not back up '$($item.Name)': $($_.Exception.Message) - installation NOT modified (backup dir: $backup)" $updateDir
    }
}
Log "OK" "previous version backed up ($moved items -> $backup)"

# ---------------------------------------------------------------------------
# 6. Apply the new files (+ restore non-package files that existed before)
# ---------------------------------------------------------------------------
try {
    foreach ($item in (Get-ChildItem -LiteralPath $staging -Force)) {
        Move-Item -LiteralPath $item.FullName -Destination (Join-Path $installDir $item.Name) -Force
    }
    Log "OK" "new version $version applied"
} catch {
    # Roll back the apply step itself before the full rollback path runs.
    Log "ERROR" "applying the new files failed: $($_.Exception.Message)"
    foreach ($item in (Get-ChildItem -LiteralPath $installDir -Force -ErrorAction SilentlyContinue)) {
        $itemFull = ""
        try { $itemFull = [System.IO.Path]::GetFullPath($item.FullName).TrimEnd('\') } catch { }
        if ($updFullForSkip -and $itemFull -eq $updFullForSkip) { continue }
        try { Move-Item -LiteralPath $item.FullName -Destination (Join-Path $backup $item.Name) -Force -ErrorAction SilentlyContinue } catch { }
    }
    foreach ($item in (Get-ChildItem -LiteralPath $backup -Force)) {
        Move-Item -LiteralPath $item.FullName -Destination (Join-Path $installDir $item.Name) -Force -ErrorAction SilentlyContinue
    }
    try { Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue } catch { }
    Fail "installation restored from backup" $updateDir
}

# Restore files that existed before but are not part of the new package
# (e.g. anything the user placed next to the browser).
$restored = 0
foreach ($item in (Get-ChildItem -LiteralPath $backup -Force)) {
    if (-not (Test-Path -LiteralPath (Join-Path $installDir $item.Name))) {
        try {
            Move-Item -LiteralPath $item.FullName -Destination (Join-Path $installDir $item.Name) -Force
            $restored++
        } catch {
            Log "WARN" "could not restore non-package file '$($item.Name)': $($_.Exception.Message)"
        }
    }
}
if ($restored -gt 0) { Log "INFO" "restored $restored non-package file(s) from the backup" }

# ---------------------------------------------------------------------------
# 7. Mark pending + relaunch
# ---------------------------------------------------------------------------
# Clear any stale health marker FIRST - a leftover health-ok from an aborted
# attempt must never satisfy this run's health check.
try { Remove-Item -LiteralPath (Join-Path $updateDir "health-ok") -Force -ErrorAction SilentlyContinue } catch { }
Set-Content -LiteralPath (Join-Path $updateDir "install-pending") -Value $version -Encoding UTF8

$exe = Join-Path $installDir "odryss.exe"
try {
    $newProc = Start-Process -FilePath $exe -WorkingDirectory $installDir -PassThru
    Log "OK" "relaunched ODRYSS (pid $($newProc.Id)); waiting for the health marker..."
} catch {
    Log "ERROR" "could not relaunch the new build: $($_.Exception.Message)"
    # Fall through to the rollback path below.
    $newProc = $null
}

# ---------------------------------------------------------------------------
# 8. Health check (the internal chrome UI main frame must load successfully)
# ---------------------------------------------------------------------------
$healthFile = Join-Path $updateDir "health-ok"
$pendingFile = Join-Path $updateDir "install-pending"
$healthy = $false
if ($newProc) {
    $deadline = (Get-Date).AddSeconds($healthSec)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 800
        if (Test-Path -LiteralPath $healthFile) { $healthy = $true; break }
        $alive = Get-Process -Id $newProc.Id -ErrorAction SilentlyContinue
        if (-not $alive) { break }
    }
}

if (-not $healthy) {
    Log "ERROR" "health check failed - the new build did not start cleanly; rolling back"
    if ($newProc) {
        $alive = Get-Process -Id $newProc.Id -ErrorAction SilentlyContinue
        if ($alive) { try { Stop-Process -Id $newProc.Id -Force } catch { } }
    }
    foreach ($item in (Get-ChildItem -LiteralPath $installDir -Force -ErrorAction SilentlyContinue)) {
        $itemFull = ""
        try { $itemFull = [System.IO.Path]::GetFullPath($item.FullName).TrimEnd('\') } catch { }
        if ($updFullForSkip -and $itemFull -eq $updFullForSkip) { continue }
        try { Move-Item -LiteralPath $item.FullName -Destination (Join-Path $backup $item.Name) -Force -ErrorAction SilentlyContinue } catch { }
    }
    foreach ($item in (Get-ChildItem -LiteralPath $backup -Force)) {
        Move-Item -LiteralPath $item.FullName -Destination (Join-Path $installDir $item.Name) -Force -ErrorAction SilentlyContinue
    }
    try { Remove-Item -LiteralPath $pendingFile -Force -ErrorAction SilentlyContinue } catch { }
    try { Remove-Item -LiteralPath $healthFile -Force -ErrorAction SilentlyContinue } catch { }
    try {
        Start-Process -FilePath $exe -WorkingDirectory $installDir
        Log "OK" "previous version restored and relaunched"
    } catch {
        Log "WARN" "could not relaunch the previous version automatically; start it from $exe"
    }
    Fail "update rolled back; the previous ODRYSS version is intact" $updateDir
}

# ---------------------------------------------------------------------------
# 9. Success - finalize
# ---------------------------------------------------------------------------
try { Remove-Item -LiteralPath $backup -Recurse -Force -ErrorAction SilentlyContinue } catch { }
try { Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue } catch { }
try { Remove-Item -LiteralPath $packagePath -Force -ErrorAction SilentlyContinue } catch { }
try { Remove-Item -LiteralPath $healthFile -Force -ErrorAction SilentlyContinue } catch { }
try { Remove-Item -LiteralPath $TaskFile -Force -ErrorAction SilentlyContinue } catch { }
$success = "version=$version;installedAt=$(Get-Date -Format 'o');sha256=$actualHash"
Set-Content -LiteralPath (Join-Path $updateDir "last-success.txt") -Value $success -Encoding UTF8
try { Remove-Item -LiteralPath (Join-Path $updateDir "last-error.txt") -Force -ErrorAction SilentlyContinue } catch { }
Log "OK" "UPDATE COMPLETE: ODRYSS $version is installed and healthy"
exit 0
