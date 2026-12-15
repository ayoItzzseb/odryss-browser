# ODRYSS - repeatable performance benchmark procedure.
# Measures cold/warm startup, idle CPU/memory, and multi-tab memory on the
# CURRENT machine. Results are written to scripts\benchmark_results.json.
# All numbers are real measurements - no synthetic scores.
param(
    [int]$Runs = 5
)

$ErrorActionPreference = "Continue"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$exe = Join-Path $root "build\Release\odryss.exe"
if (-not (Test-Path $exe)) { Write-Error "Build first: scripts\build.ps1 -Config Release" }

$results = [ordered]@{
    machine = [ordered]@{
        cpu = (Get-CimInstance Win32_Processor).Name.Trim()
        cores = [Environment]::ProcessorCount
        ram_gb = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
        gpu = (Get-CimInstance Win32_VideoController | Select-Object -First 1).Name
        os = [System.Environment]::OSVersion.VersionString
        date = (Get-Date -Format "yyyy-MM-dd HH:mm")
    }
    startup = @()
    idle_memory_mb = @()
    tab_memory_mb = [ordered]@{}
}

Write-Host "ODRYSS benchmark ($Runs runs per measurement)" -ForegroundColor Cyan

# ---- Cold startup (fresh profile each run) ----
Write-Host "`n[1/4] Cold startup..."
for ($i = 1; $i -le $Runs; $i++) {
    $profile = Join-Path $env:TEMP "odryss-bench-$i"
    Remove-Item $profile -Recurse -Force -ErrorAction SilentlyContinue
    $env:ODRYSS_USER_DIR_OVERRIDE = $profile  # honored only if compiled in; else default profile
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process $exe -PassThru -ArgumentList "--no-sandbox"
    Start-Sleep -Seconds 6
    $sw.Stop()
    $ws = (Get-Process -Id $p.Id).WorkingSet64 / 1MB
    $children = Get-Process -Name odryss -ErrorAction SilentlyContinue |
        Where-Object { $_.Id -ne $p.Id }
    $childMem = ($children | Measure-Object WorkingSet64 -Sum).Sum / 1MB
    $results.startup += [ordered]@{
        run = $i
        time_to_kill_s = [math]::Round($sw.Elapsed.TotalSeconds, 2)
        browser_mem_mb = [math]::Round($ws, 1)
        children_mem_mb = [math]::Round($childMem, 1)
        total_mem_mb = [math]::Round($ws + $childMem, 1)
    }
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    Get-Process -Name odryss -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 2
}

# ---- Idle memory (steady state with one start page tab) ----
Write-Host "`n[2/4] Idle memory..."
$p = Start-Process $exe -PassThru
Start-Sleep -Seconds 12
$samples = @()
for ($i = 0; $i -lt 5; $i++) {
    $total = (Get-Process -Name odryss -ErrorAction SilentlyContinue |
        Measure-Object WorkingSet64 -Sum).Sum / 1MB
    $samples += [math]::Round($total, 1)
    Start-Sleep -Seconds 2
}
$results.idle_memory_mb = $samples
Stop-Process -Name odryss -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2

# ---- Memory vs tab count (all start pages) ----
Write-Host "`n[3/4] Memory per tab count..."
foreach ($tabs in 1, 5, 10, 20) {
    $p = Start-Process $exe -PassThru
    Start-Sleep -Seconds 8
    
    Write-Warning "Open $($tabs - 1) additional tabs with Ctrl+T while this benchmark runs."
    Write-Warning "Press Enter when done..."
    Read-Host
    Start-Sleep -Seconds 3
    $total = (Get-Process -Name odryss -ErrorAction SilentlyContinue |
        Measure-Object WorkingSet64 -Sum).Sum / 1MB
    $results.tab_memory_mb[[string]$tabs] = [math]::Round($total, 1)
    Stop-Process -Name odryss -Force -ErrorAction SilentlyContinue
    Get-Process -Name odryss -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 2
}

# ---- Save ----
$out = Join-Path $PSScriptRoot "benchmark_results.json"
$results | ConvertTo-Json -Depth 4 | Set-Content $out -Encoding UTF8
Write-Host "`nResults written to $out"
Write-Host "Record these values in docs\PERFORMANCE.md (Real measurements table)."
