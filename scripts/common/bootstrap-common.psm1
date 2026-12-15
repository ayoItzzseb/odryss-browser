# ============================================================================
# ODRYSS bootstrap common library (Windows PowerShell 5.1+ / PowerShell 7+).
#
# Shared helpers used by fetch_cef.ps1, fetch_deps.ps1, fetch_filters.ps1,
# check_env.ps1, build.ps1 and bootstrap.ps1:
#
#   * logging with optional file sink (build\bootstrap.log)
#   * a resilient HTTP downloader with four interchangeable methods:
#       Bits  - native Windows BITS service (robust, auto-resume)
#       Net   - .NET HttpWebRequest streaming (resumable via validated HTTP
#               Range + If-Range/ETag, explicit timeouts, low memory)
#       Curl  - curl.exe (System32 Schannel build) as a convenience path
#       Iwr   - legacy Invoke-WebRequest (last resort, no resume)
#   * tar archive helpers (resolve tar.exe, integrity listing, path safety)
#   * CEF distribution validation (required files, PE machine check)
#   * Visual Studio / Windows SDK / CMake discovery (vswhere based; knows
#     that major version 18 is Visual Studio 2026 and 17 is VS 2022).
#     v0.9.5: the SDK is searched in BOTH Windows Kits install locations,
#     the registry is checked in both views, and the KitsRoot10 registry
#     value can be repaired (known Visual Studio 2026 install bug).
#
# Rules encoded here: TLS >= 1.2, no certificate validation is ever
# disabled, no downloaded file is executed, no checksums are invented
# (server Content-Length / ETag / HTTP Range are used instead).
# ============================================================================

#Requires -Version 5.1

Set-StrictMode -Version 2.0

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------
$script:OdryssLogPath = $null
$script:OdryssQuiet   = $false
$script:OdryssSdkBest  = $null   # last validated Windows SDK (SDK discovery below)
$script:OdryssSdkProbe = $null   # trace of the last SDK probe (debugging aid)

function Set-OdryssBootstrapLog {
    # Route Write-Odryss* output into a log file as well as the console.
    param([string]$Path)
    $script:OdryssLogPath = $Path
    if ($Path) {
        try {
            $dir = Split-Path -Parent $Path
            if ($dir -and -not (Test-Path $dir)) {
                New-Item -ItemType Directory -Force -Path $dir | Out-Null
            }
        } catch { }
    }
}

function Set-OdryssQuiet {
    param([bool]$Quiet)
    $script:OdryssQuiet = $Quiet
}

function Write-OdryssLog {
    param([string]$Message)
    if ($script:OdryssLogPath) {
        try {
            Add-Content -LiteralPath $script:OdryssLogPath `
                -Value ("[{0}] {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $Message) `
                -Encoding UTF8
        } catch { }
    }
}

function Write-OdryssStage {
    param([string]$Name)
    Write-Host ""
    Write-Host "================================================================" -ForegroundColor Cyan
    Write-Host "  $Name" -ForegroundColor Cyan
    Write-Host "================================================================" -ForegroundColor Cyan
    Write-OdryssLog "STAGE: $Name"
}

function Write-OdryssInfo {
    param([string]$Message)
    if (-not $script:OdryssQuiet) { Write-Host "  $Message" }
    Write-OdryssLog "INFO: $Message"
}

function Write-OdryssOk {
    param([string]$Message)
    if (-not $script:OdryssQuiet) { Write-Host "  [ok] $Message" -ForegroundColor Green }
    Write-OdryssLog "OK: $Message"
}

function Write-OdryssWarn {
    param([string]$Message)
    if (-not $script:OdryssQuiet) { Write-Host "  [warn] $Message" -ForegroundColor Yellow }
    Write-OdryssLog "WARN: $Message"
}

function Write-OdryssFail {
    param([string]$Message)
    Write-Host "  [FAIL] $Message" -ForegroundColor Red
    Write-OdryssLog "FAIL: $Message"
}

# ---------------------------------------------------------------------------
# Formatting
# ---------------------------------------------------------------------------
function Format-OdryssBytes {
    # Human-readable byte count (avoids "0.0 MB" for small files).
    param([long]$Bytes)
    if ($Bytes -lt 1KB) { return "$Bytes B" }
    if ($Bytes -lt 1MB) { return ("{0:N1} KB" -f ($Bytes / 1KB)) }
    if ($Bytes -lt 1GB) { return ("{0:N1} MB" -f ($Bytes / 1MB)) }
    return ("{0:N2} GB" -f ($Bytes / 1GB))
}

# ---------------------------------------------------------------------------
# Environment basics
# ---------------------------------------------------------------------------
function Test-OdryssWindows {
    # True when running on Windows (PowerShell 5.1 is always Windows;
    # PowerShell 7+ sets $IsWindows).
    if ($PSVersionTable.PSEdition -eq "Desktop") { return $true }
    if ($PSVersionTable.ContainsKey("IsWindows")) { return [bool]$PSVersionTable.IsWindows }
    return ([System.Environment]::OSVersion.Platform -eq [System.PlatformID]::Win32NT)
}

function Enable-OdryssTls12 {
    # Make sure TLS 1.2 is available for .NET Framework (Windows PowerShell
    # 5.1). Never weakens anything - only adds stronger protocols.
    try {
        [Net.ServicePointManager]::SecurityProtocol =
            ([Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12)
    } catch { }
}

# Applied once at import time.
Enable-OdryssTls12

# ---------------------------------------------------------------------------
# HTTP HEAD helper
# ---------------------------------------------------------------------------
function Get-OdryssHttpFileInfo {
    # Returns the server's view of the file: expected size, ETag and whether
    # byte-range resume is possible. Returns $null when the server cannot be
    # reached (the caller decides whether that is fatal).
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [int]$ConnectTimeoutSec = 30,
        [int]$ReadTimeoutSec = 90
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $req = [System.Net.HttpWebRequest]::Create($Url)
        $req.Method = "HEAD"
        $req.Timeout = $ConnectTimeoutSec * 1000
        $req.ReadWriteTimeout = $ReadTimeoutSec * 1000
        $req.UserAgent = "ODRYSS-bootstrap/1.0"
        $req.AllowAutoRedirect = $true
        $resp = $req.GetResponse()
        try {
            $acceptRanges = "$($resp.Headers["Accept-Ranges"])" -eq "bytes"
            $len = $resp.ContentLength
            if ($len -lt 0) { $len = 0 }
            return [pscustomobject]@{
                StatusCode   = [int]$resp.StatusCode
                Length       = $len
                ETag         = "$($resp.Headers["ETag"])"
                LastModified = "$($resp.Headers["Last-Modified"])"
                AcceptRanges = $acceptRanges
            }
        } finally {
            $resp.Close()
        }
    } catch [System.Net.WebException] {
        $desc = Get-OdryssFailureDescription $_.Exception
        Write-OdryssWarn "HEAD request failed: $desc"
        return $null
    } catch {
        Write-OdryssWarn "HEAD request failed: $($_.Exception.Message)"
        return $null
    } finally {
        $ErrorActionPreference = $prev
    }
}

# ---------------------------------------------------------------------------
# Error classification (network vs HTTP vs interrupted vs protocol)
# ---------------------------------------------------------------------------
function Get-OdryssFailureDescription {
    param([System.Exception]$Exception)
    $ex = $Exception
    while ($ex -ne $null) {
        if ($ex -is [System.Net.WebException]) {
            $msg = "network failure"
            switch ("$($ex.Status)") {
                "ConnectFailure"        { $msg = "could not connect to the server (network/firewall/proxy or server down)" }
                "NameResolutionFailure" { $msg = "DNS lookup failed (check internet connectivity)" }
                "Timeout"               { $msg = "connection timed out" }
                "SecureChannelFailure"  { $msg = "TLS/SSL handshake failed" }
                "ConnectionClosed"      { $msg = "connection closed by the remote host (download interrupted)" }
                "ReceiveFailure"        { $msg = "connection dropped while receiving data (download interrupted)" }
                "SendFailure"           { $msg = "connection dropped while sending data" }
                "KeepAliveFailure"      { $msg = "connection dropped mid-download" }
                "PipelineFailure"       { $msg = "request pipeline aborted (connection lost)" }
                "ProtocolError"         { $msg = "server returned an HTTP error" }
                "TrustFailure"          { $msg = "TLS certificate could not be trusted (certificate validation stays ON)" }
                "ProxyFailure"          { $msg = "proxy rejected the request" }
                "ServerProtocolViolation" { $msg = "server sent an invalid HTTP response" }
            }
            if ($msg -eq "server returned an HTTP error" -and $ex.Response -ne $null) {
                try {
                    $r = [System.Net.HttpWebResponse]$ex.Response
                    $msg = "HTTP {0} {1}" -f [int]$r.StatusCode, $r.StatusDescription
                } catch { }
            }
            return $msg
        }
        if ($ex -is [System.IO.IOException]) {
            return "stream failed unexpectedly (download interrupted or corrupt data)"
        }
        if ($ex -is [System.OperationCanceledException]) {
            return "operation was cancelled"
        }
        $ex = $ex.InnerException
    }
    return $Exception.Message
}

# ---------------------------------------------------------------------------
# Method: BITS (Windows only)
# ---------------------------------------------------------------------------
function Test-OdryssBitsAvailable {
    if (-not (Test-OdryssWindows)) { return $false }
    if (-not (Get-Command Start-BitsTransfer -ErrorAction SilentlyContinue)) { return $false }
    try {
        $svc = Get-Service -Name BITS -ErrorAction Stop
        if ($svc.Status -ne "Running") {
            try { Start-Service -Name BITS -ErrorAction Stop } catch {
                return $false  # cannot start the service -> not available
            }
        }
        return $true
    } catch {
        return $false
    }
}

function Invoke-OdryssBitsDownload {
    # Downloads straight to $OutPath. BITS manages its own retries and
    # resume internally (RetryInterval / RetryTimeout). On failure the
    # partial destination is removed because BITS pre-allocates the file,
    # so its partial content cannot be reused as a HTTP-Range base.
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$OutPath,
        [long]$ServerSize = 0,
        [int]$OverallTimeoutSec = 1800
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $job = Start-BitsTransfer -Source $Url -Destination $OutPath `
            -Asynchronous -DisplayName "ODRYSS download" `
            -RetryInterval 5 -RetryTimeout 900 `
            -ErrorAction Stop
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        while ($true) {
            Start-Sleep -Milliseconds 800
            $current = Get-BitsTransfer | Where-Object { $_.JobId -eq $job.JobId }
            if (-not $current) { throw "BITS job disappeared unexpectedly" }
            $state = "$($current.JobState)"
            $done  = [int64]$current.BytesTransferred
            $total = [int64]$current.BytesTotal
            if ($total -le 0 -and $ServerSize -gt 0) { $total = $ServerSize }
            if (-not $script:OdryssQuiet) {
                $pct = 0
                if ($total -gt 0) { $pct = [Math]::Min(100, ($done / $total) * 100) }
                Write-Progress -Id 7 -Activity "Downloading (BITS)" `
                    -Status ("{0:N1} of {1:N1} MB" -f ($done / 1MB), ($total / 1MB)) `
                    -PercentComplete $pct
            }
            if ($state -eq "Transferred") {
                Complete-BitsTransfer -BitsJob $current -ErrorAction Stop
                Write-Progress -Id 7 -Activity "Downloading (BITS)" -Completed
                break
            }
            if ($state -eq "Errored" -or $state -eq "Cancelled") {
                $reason = "$($current.ErrorDescription)"
                try { Remove-BitsTransfer -BitsJob $current -ErrorAction SilentlyContinue } catch { }
                Write-Progress -Id 7 -Activity "Downloading (BITS)" -Completed
                if ($reason) { throw "BITS job ${state}: ${reason}" } else { throw "BITS job $state" }
            }
            if ($sw.Elapsed.TotalSeconds -gt $OverallTimeoutSec) {
                try { Remove-BitsTransfer -BitsJob $current -ErrorAction SilentlyContinue } catch { }
                Write-Progress -Id 7 -Activity "Downloading (BITS)" -Completed
                throw "BITS download exceeded the overall time limit of $OverallTimeoutSec seconds"
            }
        }
        if (-not (Test-Path -LiteralPath $OutPath)) { throw "BITS reported success but the file is missing" }
        return [pscustomobject]@{ Bytes = (Get-Item -LiteralPath $OutPath).Length; ResumedFrom = 0 }
    } finally {
        $ErrorActionPreference = $prev
    }
}

# ---------------------------------------------------------------------------
# Method: Net (HttpWebRequest streaming, validated Range resume)
# ---------------------------------------------------------------------------
function Invoke-OdryssNetDownload {
    # Streams the response body to $PartPath in 1 MB chunks (constant memory)
    # with explicit connect/read timeouts, per-attempt classification and a
    # verified HTTP-Range resume:
    #   * resume only when the server announced "Accept-Ranges: bytes" AND a
    #     server size is known AND the partial file is smaller than it;
    #   * If-Range/ETag guards against the remote file changing mid-resume;
    #   * a 200 answer to a range request restarts from zero (never appends);
    #   * 416 (part too large) truncates the partial file and retries;
    #   * the final size is verified against the server size when known.
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$PartPath,
        [long]$ServerSize = 0,
        [string]$ServerETag = "",
        [bool]$ServerAcceptRanges = $false,
        [int]$ConnectTimeoutSec = 30,
        [int]$ReadTimeoutSec = 90,
        [int]$MaxAttempts = 3,
        [int]$RetryDelaySec = 4
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        for ($attempt = 1; $attempt -le $MaxAttempts; $attempt++) {
            $partSize = 0
            if (Test-Path -LiteralPath $PartPath) {
                $partSize = (Get-Item -LiteralPath $PartPath).Length
            }
            $canResume = ($partSize -gt 0 -and $ServerSize -gt 0 -and
                          $partSize -lt $ServerSize -and $ServerAcceptRanges)
            if ($partSize -gt 0 -and -not $canResume) {
                # Stale or unusable partial: never append blindly - restart.
                Write-OdryssInfo ("discarding unusable partial file ({0:N1} MB, resume not possible)" -f ($partSize / 1MB))
                Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                $partSize = 0
            }

            $req = [System.Net.HttpWebRequest]::Create($Url)
            $req.Method = "GET"
            $req.Timeout = $ConnectTimeoutSec * 1000
            $req.ReadWriteTimeout = $ReadTimeoutSec * 1000
            $req.UserAgent = "ODRYSS-bootstrap/1.0"
            $req.AllowAutoRedirect = $true
            if ($canResume) {
                # Distributions are far below 2 GB; an int range start is safe.
                if ($partSize -gt [int]::MaxValue) {
                    Write-OdryssWarn "partial file exceeds 2 GB - restarting from scratch"
                    Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                    $partSize = 0
                } else {
                    $req.AddRange([int]$partSize)
                    if ($ServerETag) {
                        try { $req.Headers[[System.Net.HttpRequestHeader]::IfRange] = $ServerETag } catch { }
                    }
                }
            }

            $resp = $null
            try {
                $resp = $req.GetResponse()
            } catch [System.Net.WebException] {
                if ("$($_.Exception.Status)" -eq "ProtocolError") {
                    try {
                        $r = [System.Net.HttpWebResponse]$_.Exception.Response
                        if ([int]$r.StatusCode -eq 416) {
                            # Partial file is not a valid base (too large/stale).
                            Write-OdryssInfo "server rejected the resume range (HTTP 416) - restarting from scratch"
                            Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                            continue
                        }
                    } catch { }
                }
                throw
            }

            try {
                $status = [int]$resp.StatusCode
                $segment = $resp.ContentLength
                if ($segment -lt 0) { $segment = 0 }
                # $total always means the FULL file size once known.
                $total = 0

                if ($status -eq 206) {
                    $cr = "$($resp.Headers["Content-Range"])"
                    if ($cr -match '^bytes\s+(\d+)-(\d+)/(\d+|\*)$') {
                        $start = [long]$matches[1]
                        if ($matches[3] -ne "*") { $total = [long]$matches[3] }
                        if ($start -ne $partSize) {
                            Write-OdryssInfo "server resume offset ($start) does not match the partial file ($partSize) - restarting from scratch"
                            Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                            $partSize = 0
                        }
                    } else {
                        Write-OdryssInfo "unparseable Content-Range ($cr) - restarting from scratch"
                        Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                        $partSize = 0
                    }
                } elseif ($status -eq 200 -and $partSize -gt 0) {
                    # Server ignored the Range header - do NOT append to the
                    # partial file; start over.
                    Write-OdryssInfo "server ignored the resume request (HTTP 200) - restarting from scratch"
                    Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                    $partSize = 0
                }

                if ($total -eq 0) { $total = $ServerSize }
                if ($total -eq 0 -and $status -eq 200) { $total = $segment }
                if ($status -eq 206 -and $total -gt 0 -and $segment -gt 0 -and
                    ($partSize + $segment) -ne $total) {
                    Write-OdryssInfo "server sent an unexpected resume segment ($segment bytes) - restarting from scratch"
                    Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                    $partSize = 0
                }

                $mode = if ($partSize -gt 0) { [System.IO.FileMode]::Append } else { [System.IO.FileMode]::Create }
                $fs = [System.IO.File]::Open($PartPath, $mode, [System.IO.FileAccess]::Write)
                $stream = $resp.GetResponseStream()
                $buffer = New-Object byte[] (1MB)
                $sw = [System.Diagnostics.Stopwatch]::StartNew()
                try {
                    while ($true) {
                        $read = $stream.Read($buffer, 0, $buffer.Length)
                        if ($read -le 0) { break }
                        $fs.Write($buffer, 0, $read)
                        if (-not $script:OdryssQuiet) {
                            $pos = $fs.Length
                            if ($total -gt 0) {
                                $speed = $pos / [Math]::Max($sw.Elapsed.TotalSeconds, 0.5) / 1KB
                                Write-Progress -Id 7 -Activity "Downloading" `
                                    -Status ("{0:N1} of {1:N1} MB ({2:N0} KB/s)" -f ($pos / 1MB), ($total / 1MB), $speed) `
                                    -PercentComplete ([Math]::Min(100, ($pos / $total) * 100))
                            } else {
                                Write-Progress -Id 7 -Activity "Downloading" -Status ("{0:N1} MB" -f ($pos / 1MB))
                            }
                        }
                    }
                } finally {
                    $fs.Flush()
                    $fs.Close()
                    $stream.Close()
                }
                Write-Progress -Id 7 -Activity "Downloading" -Completed

                $written = (Get-Item -LiteralPath $PartPath).Length
                if ($total -gt 0 -and $written -ne $total) {
                    throw ("download incomplete: got {0:N0} of {1:N0} bytes (connection interrupted)" -f $written, $total)
                }
                $resumed = 0
                if ($status -eq 206) { $resumed = $partSize }
                return [pscustomobject]@{
                    Bytes       = $written
                    ResumedFrom = $resumed
                    Total       = $total
                }
            } finally {
                if ($resp) { $resp.Close() }
            }
        }
        throw "download did not complete within $MaxAttempts attempts"
    } finally {
        $ErrorActionPreference = $prev
    }
}

# ---------------------------------------------------------------------------
# Method: Curl
# ---------------------------------------------------------------------------
function Resolve-OdryssCurl {
    if ($env:SystemRoot) {
        $sysCurl = Join-Path $env:SystemRoot "System32\curl.exe"
        if (Test-Path -LiteralPath $sysCurl) { return $sysCurl }
    }
    $cmd = Get-Command curl.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $cmd = Get-Command curl -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Invoke-OdryssCurlDownload {
    # curl.exe path. Native stderr is NOT redirected/piped (that combination
    # turns curl's progress output into a terminating error in Windows
    # PowerShell 5.1 when $ErrorActionPreference is Stop - the bug that made
    # the old Invoke-WebRequest fallback unreachable). Exit codes are
    # classified manually and resume is validated via the server size.
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$PartPath,
        [long]$ServerSize = 0,
        [bool]$ServerAcceptRanges = $false,
        [string]$CurlExe = "",
        [int]$ConnectTimeoutSec = 30,
        [int]$MaxAttempts = 3,
        [int]$RetryDelaySec = 4
    )
    if (-not $CurlExe) { $CurlExe = Resolve-OdryssCurl }
    if (-not $CurlExe) { throw "curl.exe was not found" }
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        for ($attempt = 1; $attempt -le $MaxAttempts; $attempt++) {
            $partSize = 0
            if (Test-Path -LiteralPath $PartPath) { $partSize = (Get-Item -LiteralPath $PartPath).Length }
            $canResume = ($partSize -gt 0 -and $ServerSize -gt 0 -and
                          $partSize -lt $ServerSize -and $ServerAcceptRanges)
            if ($partSize -gt 0 -and -not $canResume) {
                Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                $partSize = 0
            }
            $curlArgs = @("-L", "--fail", "--connect-timeout", "$ConnectTimeoutSec",
                          "--retry", "2", "--retry-delay", "2", "--progress-bar",
                          "-o", $PartPath)
            if ($canResume) { $curlArgs += @("-C", "-") }
            $curlArgs += $Url

            & $CurlExe @curlArgs
            $rc = $LASTEXITCODE
            if ($rc -eq 0) {
                if (-not (Test-Path -LiteralPath $PartPath)) { throw "curl reported success but the file is missing" }
                $size = (Get-Item -LiteralPath $PartPath).Length
                if ($ServerSize -gt 0 -and $size -ne $ServerSize) {
                    throw ("curl download is incomplete: got {0:N0} of {1:N0} bytes" -f $size, $ServerSize)
                }
                $resumed = 0
                if ($canResume) { $resumed = $partSize }
                return [pscustomobject]@{ Bytes = $size; ResumedFrom = $resumed }
            }
            if ($rc -eq 33) {
                # "HTTP server doesn't seem to support byte ranges" - retry
                # from scratch on the next attempt.
                Write-OdryssInfo "curl: server does not support resume - restarting from scratch"
                Remove-Item -LiteralPath $PartPath -Force -ErrorAction SilentlyContinue
                continue
            }
            $desc = switch ($rc) {
                7  { "could not connect (connection refused)" }
                22 { "server returned an HTTP error" }
                28 { "connection timed out" }
                35 { "TLS/SSL handshake failed" }
                47 { "too many redirects" }
                56 { "connection dropped while receiving data (download interrupted)" }
                63 { "file size exceeded the internal limit" }
                default { "curl failed (exit code $rc)" }
            }
            if ($attempt -lt $MaxAttempts) {
                Write-OdryssWarn "curl attempt $attempt/$MaxAttempts failed: $desc - retrying in $RetryDelaySec s"
                Start-Sleep -Seconds $RetryDelaySec
            } else {
                throw $desc
            }
        }
        throw "curl did not succeed within $MaxAttempts attempts"
    } finally {
        $ErrorActionPreference = $prev
    }
}

# ---------------------------------------------------------------------------
# Method: Invoke-WebRequest (last resort)
# ---------------------------------------------------------------------------
function Invoke-OdryssIwrDownload {
    # Whole-response fallback used only when BITS, the .NET streaming path
    # and curl are all unavailable. No resume. The progress preference is
    # silenced because rendering the progress bar makes IWR ~10x slower.
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$PartPath,
        [long]$ServerSize = 0
    )
    $prevEap = $ErrorActionPreference
    $prevProg = $ProgressPreference
    $ErrorActionPreference = "Continue"
    $ProgressPreference = "SilentlyContinue"
    try {
        Invoke-WebRequest -Uri $Url -OutFile $PartPath -UseBasicParsing
        if (-not (Test-Path -LiteralPath $PartPath)) { throw "Invoke-WebRequest produced no file" }
        $size = (Get-Item -LiteralPath $PartPath).Length
        if ($ServerSize -gt 0 -and $size -ne $ServerSize) {
            throw ("Invoke-WebRequest download is incomplete: got {0:N0} of {1:N0} bytes" -f $size, $ServerSize)
        }
        return [pscustomobject]@{ Bytes = $size; ResumedFrom = 0 }
    } finally {
        $ErrorActionPreference = $prevEap
        $ProgressPreference = $prevProg
    }
}

# ---------------------------------------------------------------------------
# Orchestrator
# ---------------------------------------------------------------------------
function Invoke-OdryssDownload {
    # Downloads $Url into $OutFile using the first method that works.
    # Partial data is kept in $OutFile.part and reused by the resumable
    # methods (Bits manages its own resume; Net/Curl use validated HTTP
    # Range). A small .meta.json sidecar records the server's ETag/size so
    # later runs can validate resume even if HEAD fails.
    # Returns a result object; throws when every method failed.
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$OutFile,
        [string[]]$Methods = @("Bits", "Net", "Curl", "Iwr"),
        [long]$ServerSize = 0,
        [string]$ServerETag = "",
        [bool]$ServerAcceptRanges = $false,
        [int]$ConnectTimeoutSec = 30,
        [int]$ReadTimeoutSec = 90,
        [int]$MaxAttemptsPerMethod = 3,
        [int]$RetryDelaySec = 4,
        [string]$CurlExe = ""
    )
    $outDir = Split-Path -Parent $OutFile
    if ($outDir -and -not (Test-Path -LiteralPath $outDir)) {
        New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    }
    $part = "$OutFile.part"
    $meta = "$OutFile.meta.json"

    # Remember what the server told us so a later run can validate the
    # resume even when the CDN is temporarily unreachable for HEAD.
    if ($ServerSize -gt 0) {
        try {
            @{
                url          = $Url
                size         = $ServerSize
                etag         = $ServerETag
                acceptRanges = $ServerAcceptRanges
                savedAt      = (Get-Date -Format "o")
            } | ConvertTo-Json | Set-Content -LiteralPath $meta -Encoding UTF8 -Force
        } catch { }
    }

    $attemptsLog = @()
    foreach ($method in $Methods) {
        for ($attempt = 1; $attempt -le $MaxAttemptsPerMethod; $attempt++) {
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            try {
                switch ($method) {
                    "Bits" {
                        if (-not (Test-OdryssBitsAvailable)) {
                            throw [System.InvalidOperationException] "BITS is not available"
                        }
                        Write-OdryssInfo "download method: BITS (Windows Background Intelligent Transfer)"
                        if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile -Force -ErrorAction SilentlyContinue }
                        $r = Invoke-OdryssBitsDownload -Url $Url -OutPath $OutFile -ServerSize $ServerSize
                        if ($ServerSize -gt 0 -and $r.Bytes -ne $ServerSize) {
                            throw ("BITS download incomplete: got {0:N0} of {1:N0} bytes" -f $r.Bytes, $ServerSize)
                        }
                        return [pscustomobject]@{
                            Method = "Bits"; Bytes = $r.Bytes; ResumedFrom = 0
                            Attempts = $attempt; DurationSec = [int]$sw.Elapsed.TotalSeconds
                        }
                    }
                    "Net" {
                        $suffix = ""
                        if ($attempt -gt 1) { $suffix = " (attempt $attempt)" }
                        Write-OdryssInfo "download method: .NET streaming$suffix"
                        $r = Invoke-OdryssNetDownload -Url $Url -PartPath $part `
                            -ServerSize $ServerSize -ServerETag $ServerETag `
                            -ServerAcceptRanges $ServerAcceptRanges `
                            -ConnectTimeoutSec $ConnectTimeoutSec -ReadTimeoutSec $ReadTimeoutSec `
                            -MaxAttempts $MaxAttemptsPerMethod -RetryDelaySec $RetryDelaySec
                        $size = (Get-Item -LiteralPath $part).Length
                        if ($ServerSize -gt 0 -and $size -ne $ServerSize) {
                            throw ("size mismatch: got {0:N0} bytes, server says {1:N0}" -f $size, $ServerSize)
                        }
                        Move-Item -LiteralPath $part -Destination $OutFile -Force
                        return [pscustomobject]@{
                            Method = "Net"; Bytes = $size; ResumedFrom = $r.ResumedFrom
                            Attempts = $attempt; DurationSec = [int]$sw.Elapsed.TotalSeconds
                        }
                    }
                    "Curl" {
                        if (-not $CurlExe -and -not (Resolve-OdryssCurl)) {
                            throw [System.InvalidOperationException] "curl.exe was not found"
                        }
                        $suffix = ""
                        if ($attempt -gt 1) { $suffix = " (attempt $attempt)" }
                        Write-OdryssInfo "download method: curl$suffix"
                        $r = Invoke-OdryssCurlDownload -Url $Url -PartPath $part `
                            -ServerSize $ServerSize -ServerAcceptRanges $ServerAcceptRanges `
                            -CurlExe $CurlExe -ConnectTimeoutSec $ConnectTimeoutSec `
                            -MaxAttempts $MaxAttemptsPerMethod -RetryDelaySec $RetryDelaySec
                        $size = (Get-Item -LiteralPath $part).Length
                        if ($ServerSize -gt 0 -and $size -ne $ServerSize) {
                            throw ("size mismatch: got {0:N0} bytes, server says {1:N0}" -f $size, $ServerSize)
                        }
                        Move-Item -LiteralPath $part -Destination $OutFile -Force
                        return [pscustomobject]@{
                            Method = "Curl"; Bytes = $size; ResumedFrom = $r.ResumedFrom
                            Attempts = $attempt; DurationSec = [int]$sw.Elapsed.TotalSeconds
                        }
                    }
                    "Iwr" {
                        $suffix = ""
                        if ($attempt -gt 1) { $suffix = " (attempt $attempt)" }
                        Write-OdryssInfo "download method: Invoke-WebRequest (legacy)$suffix"
                        $r = Invoke-OdryssIwrDownload -Url $Url -PartPath $part -ServerSize $ServerSize
                        $size = (Get-Item -LiteralPath $part).Length
                        if ($ServerSize -gt 0 -and $size -ne $ServerSize) {
                            throw ("size mismatch: got {0:N0} bytes, server says {1:N0}" -f $size, $ServerSize)
                        }
                        Move-Item -LiteralPath $part -Destination $OutFile -Force
                        return [pscustomobject]@{
                            Method = "Iwr"; Bytes = $size; ResumedFrom = 0
                            Attempts = $attempt; DurationSec = [int]$sw.Elapsed.TotalSeconds
                        }
                    }
                    default {
                        throw [System.ArgumentException] "unknown download method '$method'"
                    }
                }
            } catch [System.InvalidOperationException] {
                $attemptsLog += "${method}: unavailable ($($_.Exception.Message))"
                break  # method genuinely unavailable - move to the next one
            } catch [System.ArgumentException] {
                throw  # programming error - do not hide it behind retries
            } catch {
                $desc = Get-OdryssFailureDescription $_.Exception
                $attemptsLog += "${method} attempt ${attempt}: ${desc}"
                if ($method -eq "Bits" -and (Test-Path -LiteralPath $OutFile)) {
                    # BITS pre-allocates the destination; a failed BITS job
                    # leaves a full-size but incomplete file. It cannot be
                    # used as a resume base, so remove it.
                    Remove-Item -LiteralPath $OutFile -Force -ErrorAction SilentlyContinue
                }
                if ($attempt -lt $MaxAttemptsPerMethod) {
                    $delay = [Math]::Min(30, $RetryDelaySec * $attempt)
                    Write-OdryssWarn "$method attempt $attempt/$MaxAttemptsPerMethod failed: $desc - retrying in $delay s"
                    Start-Sleep -Seconds $delay
                } else {
                    Write-OdryssWarn "$method failed after $MaxAttemptsPerMethod attempts: $desc"
                }
            }
        }
    }
    $summary = ($attemptsLog -join "; ")
    throw "all download methods failed. $summary"
}

# ---------------------------------------------------------------------------
# Tar helpers
# ---------------------------------------------------------------------------
function Resolve-OdryssTar {
    if (Test-OdryssWindows) {
        $sysTar = Join-Path $env:SystemRoot "System32\tar.exe"
        if (Test-Path -LiteralPath $sysTar) { return $sysTar }
        $cmd = Get-Command tar.exe -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        $cmd = Get-Command tar -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        return $null
    }
    $cmd = Get-Command tar -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Test-OdryssTarArchive {
    # Full integrity check: `tar -t` decompresses the entire bzip2 stream,
    # so truncated or corrupt archives fail here (bzip2 CRC errors are
    # detected - no invented checksums needed). Also scans every entry name
    # for path traversal / absolute paths before anything is extracted.
    param(
        [Parameter(Mandatory = $true)][string]$ArchivePath,
        [Parameter(Mandatory = $true)][string]$TarExe
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $output = & $TarExe -tf $ArchivePath 2>&1
        $rc = $LASTEXITCODE
        if ($rc -ne 0) {
            $errLine = ($output | Where-Object { "$_" -match "error|Error|invalid|corrupt|integrity|unexpected|denied" } |
                        Select-Object -First 1)
            if (-not $errLine) { $errLine = ($output | Select-Object -Last 1) }
            $detail = ""
            if ($errLine) { $detail = ": $errLine" }
            return [pscustomobject]@{
                Valid = $false
                Reason = "archive is corrupt or truncated (tar exit $rc)$detail"
                Entries = @()
            }
        }
        $entries = @($output | ForEach-Object { "$_" } | Where-Object { $_ -and $_ -notmatch "^\s*$" })
        if ($entries.Count -eq 0) {
            return [pscustomobject]@{ Valid = $false; Reason = "archive contains no files"; Entries = @() }
        }
        foreach ($entry in $entries) {
            if ($entry -match '(^|[\\/])\.\.([\\/]|$)' -or
                $entry -match '^[\\/]' -or
                $entry -match '^[A-Za-z]:') {
                return [pscustomobject]@{
                    Valid = $false
                    Reason = "unsafe archive entry (path traversal): '$entry'"
                    Entries = $entries
                }
            }
        }
        return [pscustomobject]@{ Valid = $true; Reason = ""; Entries = $entries }
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Test-OdryssBzip2Magic {
    param([Parameter(Mandatory = $true)][string]$Path)
    try {
        $fs = [System.IO.File]::OpenRead($Path)
        try {
            $b = New-Object byte[] 4
            $n = $fs.Read($b, 0, 4)
            if ($n -lt 4) { return $false }
            if ($b[0] -ne 0x42 -or $b[1] -ne 0x5A -or $b[2] -ne 0x68) { return $false }  # "BZh"
            if ($b[3] -lt 0x31 -or $b[3] -gt 0x39) { return $false }                     # '1'..'9'
            return $true
        } finally {
            $fs.Close()
        }
    } catch {
        return $false
    }
}

# ---------------------------------------------------------------------------
# PE machine check (verifies a DLL/EXE is really x64/x86/arm64)
# ---------------------------------------------------------------------------
function Get-OdryssPeMachine {
    param([Parameter(Mandatory = $true)][string]$Path)
    try {
        $fs = [System.IO.File]::OpenRead($Path)
        try {
            $header = New-Object byte[] 4096
            $n = $fs.Read($header, 0, $header.Length)
            if ($n -lt 0x40) { return "" }
            if ($header[0] -ne 0x4D -or $header[1] -ne 0x5A) { return "" }  # "MZ"
            $peOffset = [BitConverter]::ToInt32($header, 0x3C)
            if ($peOffset -lt 0 -or ($peOffset + 6) -gt $n) { return "" }
            if ($header[$peOffset] -ne 0x50 -or $header[$peOffset + 1] -ne 0x45 -or
                $header[$peOffset + 2] -ne 0 -or $header[$peOffset + 3] -ne 0) { return "" }  # "PE\0\0"
            $machine = [BitConverter]::ToUInt16($header, $peOffset + 4)
            switch ($machine) {
                0x8664 { return "x64" }
                0x014C { return "x86" }
                0xAA64 { return "arm64" }
                default { return ("0x{0:X4}" -f $machine) }
            }
        } finally {
            $fs.Close()
        }
    } catch {
        return ""
    }
}

# ---------------------------------------------------------------------------
# CEF distribution validation
# ---------------------------------------------------------------------------
function Test-OdryssCefDirectory {
    # Validates an extracted (or installed) CEF binary distribution.
    # Returns an object with Valid=$false+Reason when invalid; Valid=$true
    # plus version/platform details when OK. -RequireWindows also enforces
    # that the libcef.dll PE header is x64 and the README says windows64.
    param(
        [Parameter(Mandatory = $true)][string]$CefDir,
        [switch]$RequireWindows
    )
    $result = [pscustomobject]@{ Valid = $false; Reason = ""; Version = ""; Platform = "" }

    # (path segments kept portable - Join-Path chains work on Windows and Linux)
    # Matches the real CEF 158 windows64 minimal layout: chrome_elf.dll and
    # bootstrap.exe are required by the Chrome-runtime sandbox model (the
    # static cef_sandbox.lib is no longer distributed).
    $required = @(
        @{ Seg = @("cmake", "FindCEF.cmake");    Why = "CMake package file" }
        @{ Seg = @("include", "cef_app.h");      Why = "CEF headers" }
        @{ Seg = @("Release", "libcef.dll");     Why = "CEF runtime library" }
        @{ Seg = @("Release", "libcef.lib");     Why = "CEF import library" }
        @{ Seg = @("Release", "chrome_elf.dll"); Why = "Chrome runtime loader" }
        @{ Seg = @("Release", "bootstrap.exe");  Why = "CEF bootstrap launcher (sandbox model)" }
    )
    foreach ($item in $required) {
        $full = $CefDir
        foreach ($seg in $item.Seg) { $full = Join-Path $full $seg }
        if (-not (Test-Path -LiteralPath $full)) {
            $result.Reason = "missing required file $($item.Seg -join '/') ($($item.Why))"
            return $result
        }
    }

    $readme = Join-Path $CefDir "README.txt"
    if (Test-Path -LiteralPath $readme) {
        $lines = Get-Content -LiteralPath $readme -ErrorAction SilentlyContinue
        foreach ($line in $lines) {
            if ($line -match "^CEF Version:\s*(.+)$") { $result.Version = $matches[1].Trim() }
            if ($line -match "^Platform:\s*(.+)$")    { $result.Platform = $matches[1].Trim() }
        }
    }

    if ($RequireWindows) {
        $libcef = Join-Path (Join-Path $CefDir "Release") "libcef.dll"
        $machine = Get-OdryssPeMachine $libcef
        if ($machine -ne "x64") {
            $result.Reason = "Release/libcef.dll is not a Windows x64 binary (PE machine: '$machine')"
            return $result
        }
        if ($result.Platform -and $result.Platform -notmatch "windows64") {
            $result.Reason = "distribution README says Platform: $($result.Platform) (expected windows64)"
            return $result
        }
    }

    $result.Valid = $true
    return $result
}

# ---------------------------------------------------------------------------
# Visual Studio discovery (vswhere)
# ---------------------------------------------------------------------------
function Resolve-OdryssVswhere {
    $path = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if ($path -and (Test-Path -LiteralPath $path)) { return $path }
    return $null
}

function Get-OdryssVsProductName {
    param([int]$MajorVersion)
    switch ($MajorVersion) {
        18      { return "Visual Studio 2026" }
        17      { return "Visual Studio 2022" }
        16      { return "Visual Studio 2019" }
        default { return "Visual Studio (unsupported major version $MajorVersion)" }
    }
}

function Get-OdryssVsGeneratorName {
    param([int]$MajorVersion)
    switch ($MajorVersion) {
        18      { return "Visual Studio 18 2026" }   # needs CMake >= 4.2
        17      { return "Visual Studio 17 2022" }   # needs CMake >= 3.19
        default { return $null }
    }
}

function Get-OdryssVsInstance {
    # Locates the newest VS instance (with the C++ x64 toolchain unless
    # -NoRequireCpp). Returns $null or:
    #   Path, Version (e.g. 18.4.x), MajorVersion, ProductName,
    #   DisplayVersion, HasCpp
    param(
        [string]$VswherePath = "",
        [switch]$NoRequireCpp
    )
    if (-not $VswherePath) { $VswherePath = Resolve-OdryssVswhere }
    if (-not $VswherePath -or -not (Test-Path -LiteralPath $VswherePath)) { return $null }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $vswhereArgs = @("-latest", "-products", "*", "-format", "json")
        if (-not $NoRequireCpp) { $vswhereArgs += @("-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64") }
        $json = (& $VswherePath @vswhereArgs 2>$null | Out-String)
        if (-not $json.Trim()) { return $null }
        $items = @(ConvertFrom-Json $json)
        if ($items.Count -eq 0) { return $null }
        $v = $items[0]
        $version = "$($v.installationVersion)"
        $major = 0
        if ($version -match "^(\d+)\.") { $major = [int]$matches[1] }
        $display = ""
        try { $display = "$($v.catalog.productDisplayVersion)" } catch { $display = "" }
        if (-not $display) { $display = $version }
        return [pscustomobject]@{
            Path           = "$($v.installationPath)"
            Version        = $version
            MajorVersion   = $major
            ProductName    = Get-OdryssVsProductName $major
            DisplayVersion = $display
            HasCpp         = (-not $NoRequireCpp)
        }
    } catch {
        Write-OdryssWarn "vswhere query failed: $($_.Exception.Message)"
        return $null
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Test-OdryssClToolset {
    # Verifies cl.exe actually exists for the Hostx64/x64 toolset.
    # Returns the MSVC toolset version folder name (e.g. "14.50.xxxxx") or $null.
    param([Parameter(Mandatory = $true)][string]$VsPath)
    $toolsRoot = Join-Path $VsPath "VC\Tools\MSVC"
    if (-not (Test-Path -LiteralPath $toolsRoot)) { return $null }
    $candidates = Get-ChildItem -LiteralPath $toolsRoot -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending
    foreach ($dir in $candidates) {
        $cl = Join-Path $dir.FullName "bin\Hostx64\x64\cl.exe"
        if (Test-Path -LiteralPath $cl) { return $dir.Name }
    }
    return $null
}

# ---------------------------------------------------------------------------
# Windows SDK discovery (multi-source: vswhere, registry, filesystem)
# ---------------------------------------------------------------------------
function Get-OdryssWindowsSdkInfo {
    # Finds the installed Windows 10/11 SDK from whichever source works.
    # Returns $null or { Root, Version, Source }.
    #
    # v0.9.4: every candidate is VALIDATED before it is reported - the tree
    #   must contain Include\<v>\um, Include\<v>\ucrt and
    #   Lib\<v>\um\x64\kernel32.lib (the exact file MSBuild cannot find when
    #   the SDK is missing or half-installed, which makes CMake configure
    #   fail within seconds at compiler detection). Registry access is
    #   silenced: Start-Transcript records even caught cmdlet errors, and
    #   the old "PS>TerminatingError(Get-ItemProperty)" lines looked
    #   alarming.
    #
    # v0.9.5 (written for a Visual Studio 2026 machine where all three
    #   v0.9.4 sources missed a healthy SDK):
    #   * BOTH Windows Kits install locations are scanned -
    #     "C:\Program Files (x86)\Windows Kits\10" (classic) and
    #     "C:\Program Files\Windows Kits\10" (new VS 2026 layout).
    #     Visual Studio 2026 has a known install bug that can write the
    #     KitsRoot10 registry value to the wrong one of the two, so no
    #     single root can be trusted.
    #   * the registry is checked in BOTH views: Installed Roots (64-bit
    #     and WOW6432Node) plus the legacy Microsoft SDKs keys (both).
    #   * new ODRYSS_WINDOWS_KITS_DIR override, checked first, for SDKs in
    #     non-standard locations.
    #   * every probe step is recorded; Show-OdryssSdkProbeReport prints
    #     the trace so a failure log is always decisive.
    param([string]$VswherePath = "")

    $script:OdryssSdkBest  = $null
    $script:OdryssSdkProbe = New-Object System.Collections.Generic.List[string]

    $sysDrive = "$env:SystemDrive"
    if (-not $sysDrive) { $sysDrive = "C:" }
    $classicBase = "${env:ProgramFiles(x86)}"
    if (-not $classicBase) { $classicBase = "$sysDrive\Program Files (x86)" }
    $classicRoot = "$classicBase\Windows Kits\10"
    $newRoot     = "$sysDrive\Program Files\Windows Kits\10"

    $script:OdryssSdkProbe.Add("ProgramFiles(x86) = $classicBase")
    $script:OdryssSdkProbe.Add("SystemDrive     = $sysDrive")
    if ($env:ODRYSS_WINDOWS_KITS_DIR) {
        $script:OdryssSdkProbe.Add("ODRYSS_WINDOWS_KITS_DIR = $($env:ODRYSS_WINDOWS_KITS_DIR)")
    }

    function Update-SdkBest([string]$root, [string]$version, [string]$source) {
        if (-not $root) { return }
        $root = "$root".Trim()
        if (-not $root) { return }
        if (-not (Test-Path -LiteralPath $root)) {
            $script:OdryssSdkProbe.Add("  [$source] root '$root' does not exist")
            return
        }
        $script:OdryssSdkProbe.Add("  [$source] root '$root' exists")
        # Candidates: the reported version first, then everything under
        # <root>\Include (newest first, numeric). The first COMPLETE
        # candidate wins.
        $candidates = @()
        $vTrim = "$version".Trim()
        if ($vTrim -match '^\d+\.\d+\.\d+(\.\d+)?$') { $candidates += $vTrim }
        $includeDir = Join-Path $root "Include"
        $seen = @()
        if (Test-Path -LiteralPath $includeDir) {
            $dirs = Get-ChildItem -LiteralPath $includeDir -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^\d+\.\d+\.\d+(\.\d+)?$' } |
                Sort-Object { [version]$_.Name } -Descending
            foreach ($d in $dirs) {
                $candidates += $d.Name
                $seen += $d.Name
            }
        }
        if ($seen.Count -gt 0) {
            $script:OdryssSdkProbe.Add("    Include versions: $($seen -join ', ')")
        } else {
            $script:OdryssSdkProbe.Add("    no SDK version folders under '$includeDir'")
        }
        foreach ($v in @($candidates | Select-Object -Unique)) {
            $umInc   = Join-Path $root "Include\$v\um"
            $ucrtInc = Join-Path $root "Include\$v\ucrt"
            $k32Lib  = Join-Path $root "Lib\$v\um\x64\kernel32.lib"
            $missing = @()
            if (-not (Test-Path -LiteralPath $umInc))   { $missing += "Include\$v\um" }
            if (-not (Test-Path -LiteralPath $ucrtInc)) { $missing += "Include\$v\ucrt" }
            if (-not (Test-Path -LiteralPath $k32Lib))  { $missing += "Lib\$v\um\x64\kernel32.lib" }
            if ($missing.Count -eq 0) {
                $script:OdryssSdkProbe.Add("    version $v is COMPLETE - accepted")
                $cur = $script:OdryssSdkBest
                if (-not $cur -or [version]$v -gt [version]$cur.NormalizedVersion) {
                    $script:OdryssSdkBest = [pscustomobject]@{
                        Root = $root; Version = $v; Source = $source; NormalizedVersion = $v
                    }
                }
                return
            }
            $script:OdryssSdkProbe.Add("    version $v incomplete - missing: $($missing -join ', ')")
        }
    }

    # 0) explicit user override (checked first, highest trust)
    if ($env:ODRYSS_WINDOWS_KITS_DIR) {
        Update-SdkBest $env:ODRYSS_WINDOWS_KITS_DIR "" "override"
    }

    # 1) vswhere property, validated against BOTH roots
    try {
        if (-not $VswherePath) { $VswherePath = Resolve-OdryssVswhere }
        if ($VswherePath -and (Test-Path -LiteralPath $VswherePath)) {
            $sdkVer = (& $VswherePath -latest -products * -property windowsSdkVersion 2>$null |
                       Where-Object { $_ } | Select-Object -First 1)
            if ($sdkVer) {
                $script:OdryssSdkProbe.Add("vswhere windowsSdkVersion = $sdkVer")
                Update-SdkBest $classicRoot "$sdkVer" "vswhere"
                Update-SdkBest $newRoot     "$sdkVer" "vswhere"
            } else {
                $script:OdryssSdkProbe.Add("vswhere windowsSdkVersion = (not reported)")
            }
        } else {
            $script:OdryssSdkProbe.Add("vswhere = (not found)")
        }
    } catch { }

    # 2) Registry, both views. A missing key is normal on machines without
    #    the SDK; never let it write an error record (transcript noise).
    foreach ($regPath in @(
        "HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots",
        "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows Kits\Installed Roots",
        "HKLM:\SOFTWARE\Microsoft\Microsoft SDKs\Windows\v10.0",
        "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Microsoft SDKs\Windows\v10.0"
    )) {
        try {
            if (-not (Test-Path -LiteralPath $regPath)) {
                $script:OdryssSdkProbe.Add("registry $regPath - key missing (normal without SDK)")
                continue
            }
            $props = Get-ItemProperty -LiteralPath $regPath -ErrorAction SilentlyContinue
            if (-not $props) {
                $script:OdryssSdkProbe.Add("registry $regPath - key exists but not readable")
                continue
            }
            $root = $null
            $ver  = $null
            foreach ($p in @($props.PSObject.Properties)) {
                if ($p.Name -eq "KitsRoot10" -and $p.Value) {
                    $root = "$($p.Value)".TrimEnd("\")
                } elseif ($p.Name -eq "InstallationFolder" -and $p.Value -and -not $root) {
                    $root = "$($p.Value)".TrimEnd("\")
                } elseif ($p.Name -eq "ProductVersion" -and $p.Value) {
                    $ver = "$($p.Value)"
                }
            }
            if ($root) {
                $script:OdryssSdkProbe.Add("registry $regPath -> root '$root' version '$ver'")
                Update-SdkBest $root "$ver" "registry"
            } else {
                $script:OdryssSdkProbe.Add("registry $regPath - key exists, no KitsRoot10/InstallationFolder value")
            }
        } catch { }
    }

    # 3) Filesystem fallback: BOTH install locations (v0.9.4 only knew the
    #    classic x86 one - exactly what misses VS 2026 machines).
    Update-SdkBest $classicRoot "" "filesystem"
    Update-SdkBest $newRoot     "" "filesystem"

    # 4) Evidence: SDK components the Visual Studio instance itself claims.
    #    Useful when files and registry disagree; never used as proof on
    #    its own (a claimed component without files is a half-install).
    try {
        if ($VswherePath -and (Test-Path -LiteralPath $VswherePath)) {
            $json = (& $VswherePath -latest -products * -format json 2>$null | Out-String)
            if ($json -and $json.Trim()) {
                $ids = @()
                $items = @(ConvertFrom-Json $json)
                foreach ($it in $items) {
                    try {
                        foreach ($pkg in @($it.packages)) {
                            if ($pkg -and "$($pkg.id)" -match 'Windows1[01]SDK') {
                                $ids += "$($pkg.id) $($pkg.version)"
                            }
                        }
                    } catch { }
                }
                if ($ids.Count -gt 0) {
                    $script:OdryssSdkProbe.Add("vswhere SDK component(s): $($ids -join '; ')")
                } else {
                    $script:OdryssSdkProbe.Add("vswhere SDK component(s): none visible")
                }
            }
        }
    } catch { }

    if ($script:OdryssSdkBest) {
        Write-OdryssLog ("SDK found: v{0} at {1} (via {2})" -f $script:OdryssSdkBest.Version, $script:OdryssSdkBest.Root, $script:OdryssSdkBest.Source)
    } else {
        Write-OdryssLog "SDK probe: no usable Windows SDK found"
    }
    return $script:OdryssSdkBest
}

function Show-OdryssSdkProbeReport {
    # Prints everything the last SDK probe checked (console + log). Called
    # on every SDK-missing failure path so a log sent back shows exactly
    # which roots exist, which versions were seen and why each was
    # rejected.
    if (-not $script:OdryssSdkProbe -or $script:OdryssSdkProbe.Count -eq 0) {
        try { [void](Get-OdryssWindowsSdkInfo) } catch { }
    }
    Write-Host ""
    Write-Host "  SDK probe trace (paths checked, versions found, why rejected):" -ForegroundColor DarkGray
    if ($script:OdryssSdkProbe) {
        foreach ($line in @($script:OdryssSdkProbe)) {
            Write-Host "  $line" -ForegroundColor DarkGray
            Write-OdryssLog "SDK probe: $line"
        }
    }
}

function Repair-OdryssKitsRoot {
    # Aligns the KitsRoot10 registry value (Windows Kits\Installed Roots,
    # both registry views) with a Windows SDK root that was VALIDATED to
    # contain a complete SDK. Never invents a path.
    #
    # Why this exists: Visual Studio 2026 has a known install bug that can
    # write KitsRoot10 to the wrong Windows Kits folder. MSBuild then
    # computes zero include/lib paths for the SDK and every compile dies
    # with "C1083: Cannot open include file" ('ctype.h', 'stdio.h', ...)
    # even though the SDK files are fine. Microsoft's own suggested
    # workaround is correcting this registry value.
    #
    # Returns $null when nothing needed changing, otherwise
    # { State = "fixed" | "failed", Root, Lines } - "failed" means no
    # administrator rights; the caller prints the exact elevated command.
    param([Parameter(Mandatory = $true)][string]$ValidatedRoot)

    $root = $ValidatedRoot.TrimEnd("\")
    if (-not $root) { return $null }
    $want = "$root\"

    $targets = @(
        "HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots",
        "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows Kits\Installed Roots"
    )
    $lines     = @()
    $fixedAny  = $false
    foreach ($t in $targets) {
        try {
            if (-not (Test-Path -LiteralPath $t)) { continue }
            $cur = $null
            try {
                $cur = (Get-ItemProperty -LiteralPath $t -Name KitsRoot10 -ErrorAction Stop).KitsRoot10
            } catch { $cur = $null }
            if ("$cur".TrimEnd("\") -eq $root) {
                $lines += "already correct: $t -> '$cur'"
                continue
            }
            try {
                Set-ItemProperty -LiteralPath $t -Name KitsRoot10 -Value $want -Type String -ErrorAction Stop
                $fixedAny = $true
                $lines += "fixed: $t : '$cur' -> '$want'"
            } catch {
                $lines += "needs admin: could not write $t ('$cur' -> '$want'): $($_.Exception.Message.Trim())"
            }
        } catch { }
    }
    if ($lines.Count -eq 0) { return $null }
    # "already correct" in every registry view is NOT a repair. Returning it
    # as a failure made every run print the scary KitsRoot10 advisory even
    # when the registry was perfectly fine (v0.9.5 regression - seen on
    # RAWRITZME where both views were already correct).
    $needsAdmin = $false
    foreach ($l in @($lines)) {
        if ($l -like "needs admin:*") { $needsAdmin = $true }
    }
    if ($fixedAny) {
        return [pscustomobject]@{ State = "fixed"; Root = $want; Lines = $lines }
    }
    if ($needsAdmin) {
        return [pscustomobject]@{ State = "failed"; Root = $want; Lines = $lines }
    }
    return $null
}

function Invoke-OdryssKitsRootRepair {
    # Runs Repair-OdryssKitsRoot and prints a human-readable outcome. Call
    # whenever a validated SDK root is known (bootstrap stage 1, build.ps1,
    # the CMake SDK diagnosis).
    param([Parameter(Mandatory = $true)][string]$ValidatedRoot)
    $rep = $null
    try { $rep = Repair-OdryssKitsRoot -ValidatedRoot $ValidatedRoot } catch { }
    if (-not $rep) { return }
    foreach ($l in @($rep.Lines)) { Write-OdryssLog "KitsRoot10: $l" }
    if ($rep.State -eq "fixed") {
        Write-Host ""
        Write-Host "  [fix] KitsRoot10 registry corrected to '$ValidatedRoot'. Visual Studio" -ForegroundColor Yellow
        Write-Host "        2026 has a known install bug that can point it at the wrong" -ForegroundColor Yellow
        Write-Host "        Windows Kits folder, which makes MSBuild fail with 'C1083: Cannot" -ForegroundColor Yellow
        Write-Host "        open include file'. Re-run the build." -ForegroundColor Yellow
    } else {
        Write-Host ""
        Write-Host "  [fix] KitsRoot10 (registry) points at the wrong Windows Kits folder - a" -ForegroundColor Yellow
        Write-Host "        known Visual Studio 2026 install bug. MSBuild then fails with" -ForegroundColor Yellow
        Write-Host "        'C1083: Cannot open include file' even though the SDK is fine." -ForegroundColor Yellow
        Write-Host "        One-time fix - run BOTH commands in an ADMINISTRATOR prompt:" -ForegroundColor Yellow
        Write-Host ('          reg add "HKLM\SOFTWARE\Microsoft\Windows Kits\Installed Roots" /v KitsRoot10 /t REG_SZ /d "{0}\" /f' -f $ValidatedRoot) -ForegroundColor White
        Write-Host ('          reg add "HKLM\SOFTWARE\WOW6432Node\Microsoft\Windows Kits\Installed Roots" /v KitsRoot10 /t REG_SZ /d "{0}\" /f' -f $ValidatedRoot) -ForegroundColor White
    }
}

# ---------------------------------------------------------------------------
# CMake helpers
# ---------------------------------------------------------------------------
function Add-OdryssVsCmakeToPath {
    # Visual Studio bundles CMake but does not put it on PATH.
    $vs = Get-OdryssVsInstance -NoRequireCpp
    if (-not $vs) { return $false }
    $cmakeBin = Join-Path $vs.Path "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
    if (Test-Path (Join-Path $cmakeBin "cmake.exe")) {
        if (($env:PATH -split ";") -inotcontains $cmakeBin) {
            $env:PATH = "$cmakeBin;$env:PATH"
        }
        return $true
    }
    return $false
}

function Get-OdryssCmakeVersion {
    $line = (cmake --version 2>$null | Select-Object -First 1)
    if ($line -match "cmake version\s+(.+)$") { return $matches[1].Trim() }
    return ""
}

function Test-OdryssCmakeGenerator {
    # Verifies this CMake knows the requested Visual Studio generator
    # (needed because the "Visual Studio 18 2026" generator requires 4.2+).
    param([Parameter(Mandatory = $true)][string]$Generator)
    $help = (cmake --help 2>$null | Out-String)
    return $help -match [regex]::Escape($Generator)
}

# ---------------------------------------------------------------------------
# CMake step runner with full output capture (v0.9.4)
# ---------------------------------------------------------------------------
function Invoke-OdryssCmakeStep {
    # Runs cmake and tees every output line to the console AND to a log file.
    # Keeps the last lines in memory so failures can be diagnosed even when
    # Start-Transcript misses native output (PS 5.1 records cmdlet output in
    # transcripts, but native executables write directly to the console -
    # this is why CMake errors were invisible in v0.9.2/v0.9.3 transcripts).
    # Returns [pscustomobject] @{ Exit; Tail (string[]); LogPath }.
    param(
        [Parameter(Mandatory = $true)][string]$LogPath,
        [Parameter(Mandatory = $true)][string[]]$CmakeArgs
    )
    # PS 5.1 trap: a redirected native stderr line becomes an ErrorRecord
    # that throws under ErrorActionPreference=Stop. Scope it to Continue and
    # judge by $LASTEXITCODE (same pattern as the Pillow probe in build.ps1).
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $tail = New-Object System.Collections.Generic.List[string]
    $sw = $null
    try {
        $dir = Split-Path -Parent $LogPath
        if ($dir -and -not (Test-Path -LiteralPath $dir)) {
            New-Item -ItemType Directory -Force -Path $dir | Out-Null
        }
        $sw = New-Object System.IO.StreamWriter($LogPath, $false, [System.Text.Encoding]::UTF8)
    } catch { $sw = $null }
    try {
        & cmake @CmakeArgs 2>&1 | ForEach-Object {
            $line = "$_"
            if ($line) {
                Write-Host $line
                if ($sw) { try { $sw.WriteLine($line) } catch { } }
                $tail.Add($line)
                while ($tail.Count -gt 80) { [void]$tail.RemoveAt(0) }
            }
        }
    } finally {
        if ($sw) { try { $sw.Flush(); $sw.Close() } catch { } }
        $ErrorActionPreference = $prevEap
    }
    return [pscustomobject]@{
        Exit    = $LASTEXITCODE
        Tail    = @($tail)
        LogPath = $LogPath
    }
}

function Get-OdryssCmakeDiagnosis {
    # Pure pattern matcher over captured CMake/compiler output. Returns one
    # of: "sdk", "generator", "cmakecompat", "sourcedir", "compile", "lock",
    # "unknown".
    param([Parameter(Mandatory = $true)][AllowEmptyCollection()][string[]]$Lines)
    $text = ($Lines -join "`n")
    if ($text -match 'No CMAKE_(C|CXX)_COMPILER could be found' -or
        $text -match 'MSB8036' -or
        $text -match 'not able to compile a simple test program' -or
        $text -match 'LNK1104.*kernel32\.lib' -or
        $text -match 'Windows SDK version [\d.]+ (could not|was not) found' -or
        $text -match 'cannot open include file' -or
        $text -match 'fatal error C1083: Cannot open include file') { return "sdk" }
    if ($text -match 'Could not find any instance of Visual Studio' -or
        $text -match 'Could not create named generator') { return "generator" }
    if ($text -match 'Compatibility with CMake < 3\.5 has been removed') { return "cmakecompat" }
    if ($text -match 'does not appear to contain CMakeLists\.txt') { return "sourcedir" }
    if ($text -match 'error C\d+' -or $text -match 'error LNK\d+') { return "compile" }
    if ($text -match 'Error copying file' -or
        $text -match '(Access is denied|Permission denied)') { return "lock" }
    return "unknown"
}

function Show-OdryssSdkRemediation {
    # Printed by bootstrap.ps1 (stage 1), build.ps1, check_env.ps1 and the
    # CMake failure diagnosis whenever no usable Windows SDK is installed.
    Write-Host ""
    Write-Host "  The Windows SDK provides the Windows headers and kernel32.lib that" -ForegroundColor Yellow
    Write-Host "  every native Windows build links against. It is required - Visual" -ForegroundColor Yellow
    Write-Host "  Studio does not always install it with a minimal C++ setup." -ForegroundColor Yellow
    Write-Host ""
    Write-Host "  One-time fix:" -ForegroundColor White
    Write-Host "    1. Open the Visual Studio Installer (Start menu)." -ForegroundColor White
    Write-Host "    2. Next to your Visual Studio (2022 or 2026): click Modify." -ForegroundColor White
    Write-Host "    3. On the Workloads tab tick 'Desktop development with C++'." -ForegroundColor White
    Write-Host "       In the right-hand 'Installation details' panel make sure a" -ForegroundColor White
    Write-Host "       'Windows 11 SDK' entry is ticked (for example 10.0.26100)." -ForegroundColor White
    Write-Host "    4. Click Modify and let it install (about 1-2 GB)." -ForegroundColor White
    Write-Host "    5. Run START-HERE.bat again. Downloads from earlier runs are" -ForegroundColor White
    Write-Host "       reused - nothing needs to be fetched twice." -ForegroundColor White
    Write-Host ""
    Write-Host "  Command-line alternative (run as Administrator):" -ForegroundColor Yellow
    Write-Host '    & "C:\Program Files (x86)\Microsoft Visual Studio\Installer\setup.exe" modify \' -ForegroundColor White
    Write-Host '      --installPath "<your VS path - the one shown in the [ok] line above>" \' -ForegroundColor White
    Write-Host '      --add Microsoft.VisualStudio.Workload.NativeDesktop --includeRecommended --passive --norestart' -ForegroundColor White
    Write-Host ""
    Write-Host "  Standalone SDK installer (if the VS route keeps failing):" -ForegroundColor Yellow
    Write-Host "    https://developer.microsoft.com/windows/downloads/windows-sdk/" -ForegroundColor White
    Write-Host ""
    Write-Host "  Notes:" -ForegroundColor DarkGray
    Write-Host "  * The checker scans BOTH 'C:\Program Files (x86)\Windows Kits\10' and" -ForegroundColor DarkGray
    Write-Host "    'C:\Program Files\Windows Kits\10', plus the registry in both views." -ForegroundColor DarkGray
    Write-Host "    Visual Studio 2026 can install/point the SDK in either folder." -ForegroundColor DarkGray
    Write-Host "  * SDK on another drive or a custom folder? Set ODRYSS_WINDOWS_KITS_DIR" -ForegroundColor DarkGray
    Write-Host "    to that root (e.g. 'D:\Windows Kits\10') and run START-HERE.bat again." -ForegroundColor DarkGray
    Write-Host "  * Escape hatch: ODRYSS_SKIP_SDK_CHECK=1 bypasses this check." -ForegroundColor DarkGray
}

function Show-OdryssCmakeFailure {
    # Prints the failure banner: log path, the last output lines (the real
    # error) and a targeted diagnosis instead of the old generic checklist.
    param(
        [Parameter(Mandatory = $true)][string]$Title,
        [Parameter(Mandatory = $true)][object]$Result,
        [int]$TailLines = 25
    )
    Write-Host ""
    Write-Host "  ==============================================================" -ForegroundColor Red
    Write-Host "  $Title" -ForegroundColor Red
    Write-Host "  Full output saved to: $($Result.LogPath)" -ForegroundColor Yellow
    Write-Host "  ==============================================================" -ForegroundColor Red
    Write-Host ""
    Write-Host "  Last output lines (the actual error):"
    $t = @($Result.Tail)
    $start = [Math]::Max(0, $t.Count - $TailLines)
    for ($i = $start; $i -lt $t.Count; $i++) { Write-Host "    $($t[$i])" }
    $kind = Get-OdryssCmakeDiagnosis -Lines $t
    switch ($kind) {
        "sdk" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: the Windows SDK is missing, incomplete, or MSBuild is" -ForegroundColor Yellow
            Write-Host "  being pointed at the wrong SDK folder (known VS 2026 bug)." -ForegroundColor Yellow
            Show-OdryssSdkProbeReport
            $sdkNow = $null
            try { $sdkNow = Get-OdryssWindowsSdkInfo } catch { }
            if ($sdkNow) { Invoke-OdryssKitsRootRepair -ValidatedRoot $sdkNow.Root }
            Show-OdryssSdkRemediation
        }
        "generator" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: CMake could not find/accept the Visual Studio generator." -ForegroundColor Yellow
            Write-Host "  Open the VS Installer and verify 'Desktop development with C++' is" -ForegroundColor Yellow
            Write-Host "  installed for the VS shown above, and that CMake is 4.2+ for" -ForegroundColor Yellow
            Write-Host "  Visual Studio 2026. The VS-bundled CMake is used automatically." -ForegroundColor Yellow
        }
        "cmakecompat" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: a CMakeLists.txt declares cmake_minimum_required below" -ForegroundColor Yellow
            Write-Host "  3.5, which CMake 4.x rejects. Send the log back - the file and" -ForegroundColor Yellow
            Write-Host "  line are in the output above." -ForegroundColor Yellow
        }
        "sourcedir" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: CMake was pointed at a folder without CMakeLists.txt." -ForegroundColor Yellow
            Write-Host "  Re-run from the repo root; build.ps1 passes the source dir" -ForegroundColor Yellow
            Write-Host "  explicitly, so this points at a modified script." -ForegroundColor Yellow
        }
        "compile" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: C/C++ compile or link errors in the ODRYSS sources." -ForegroundColor Yellow
            Write-Host "  First error lines from the full log:" -ForegroundColor Yellow
            $firstErr = @()
            try {
                $firstErr = @(Select-String -LiteralPath $Result.LogPath `
                    -Pattern 'error C\d+|error LNK\d+' |
                    Select-Object -First 6 | ForEach-Object { $_.Line.Trim() })
            } catch { }
            foreach ($e in $firstErr) { Write-Host "    $e" -ForegroundColor White }
            Write-Host ""
            Write-Host "  Copy the lines above (or send the whole log file) back and" -ForegroundColor Yellow
            Write-Host "  it can be fixed from the real error." -ForegroundColor Yellow
        }
        "lock" {
            Write-Host ""
            Write-Host "  DIAGNOSIS: a file was locked or not writable (editor, antivirus," -ForegroundColor Yellow
            Write-Host "  OneDrive sync). Close programs using build\ or third_party\," -ForegroundColor Yellow
            Write-Host "  pause sync clients, delete build\ and retry." -ForegroundColor Yellow
        }
        default {
            Write-Host ""
            Write-Host "  No known error pattern matched - send the log file above back" -ForegroundColor Yellow
            Write-Host "  and it can be fixed from the real error." -ForegroundColor Yellow
        }
    }
    Write-OdryssLog "FAIL: $Title (diagnosis: $kind, log: $($Result.LogPath))"
}

Export-ModuleMember -Function @(
    "Set-OdryssBootstrapLog", "Set-OdryssQuiet",
    "Write-OdryssLog", "Write-OdryssStage", "Write-OdryssInfo", "Write-OdryssOk",
    "Write-OdryssWarn", "Write-OdryssFail", "Format-OdryssBytes",
    "Test-OdryssWindows", "Enable-OdryssTls12",
    "Get-OdryssHttpFileInfo", "Get-OdryssFailureDescription",
    "Test-OdryssBitsAvailable", "Invoke-OdryssBitsDownload",
    "Invoke-OdryssNetDownload", "Resolve-OdryssCurl", "Invoke-OdryssCurlDownload",
    "Invoke-OdryssIwrDownload", "Invoke-OdryssDownload",
    "Resolve-OdryssTar", "Test-OdryssTarArchive", "Test-OdryssBzip2Magic",
    "Get-OdryssPeMachine", "Test-OdryssCefDirectory",
    "Resolve-OdryssVswhere", "Get-OdryssVsProductName", "Get-OdryssVsGeneratorName",
    "Get-OdryssVsInstance", "Test-OdryssClToolset",
    "Get-OdryssWindowsSdkInfo", "Show-OdryssSdkProbeReport",
    "Repair-OdryssKitsRoot", "Invoke-OdryssKitsRootRepair",
    "Add-OdryssVsCmakeToPath", "Get-OdryssCmakeVersion", "Test-OdryssCmakeGenerator",
    "Invoke-OdryssCmakeStep", "Get-OdryssCmakeDiagnosis",
    "Show-OdryssSdkRemediation", "Show-OdryssCmakeFailure"
)
