# ============================================================================
# ODRYSS test-only HTTP server for download failure simulation.
#
# Runs a minimal HTTP/1.1 server on 127.0.0.1 and serves files from a
# directory under failure-injection routes:
#
#   /good/<file>          normal 200, Accept-Ranges: bytes, ETag v1
#   /noranges/<file>      200 but NO Accept-Ranges and Range ignored
#   /dropafter/<file>     sends headers + ?bytes=N body bytes, then closes
#                         the socket abruptly (simulated interruption)
#   /flaky/<file>         drops mid-body for the first ?failfirst=N GETs,
#                         then serves normally (HEAD never fails)
#   /hang/<file>          sends headers, then stalls (client timeout test)
#   /changedetag/<file>   like /good but with ETag v2 (If-Range test)
#   /404/<file>           HTTP 404
#   /500/<file>           HTTP 500
#
# Every request is appended to -LogFile as:
#   <method> <route>/<file> Range=<range|none> -> <status> (<bytes> bytes)
#
# Cross-platform: pure TcpListener/.NET, works in Windows PowerShell 5.1
# and PowerShell 7+ (Linux CI). Writes the chosen port to -ReadyFile.
# ============================================================================
param(
    [Parameter(Mandatory = $true)][string]$ServeDir,
    [Parameter(Mandatory = $true)][string]$ReadyFile,
    [Parameter(Mandatory = $true)][string]$LogFile,
    [int]$Port = 0
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $ServeDir)) { New-Item -ItemType Directory -Force -Path $ServeDir | Out-Null }

$listener = New-Object System.Net.Sockets.TcpListener ([System.Net.IPAddress]::Loopback, $Port)
$listener.Start()
$endpoint = $listener.LocalEndpoint -as [System.Net.IPEndPoint]
$actualPort = $endpoint.Port
Set-Content -Path $ReadyFile -Value $actualPort -Encoding ASCII

$flakyCountFile = Join-Path $ServeDir ".flaky-count"
if (-not (Test-Path $flakyCountFile)) { Set-Content -Path $flakyCountFile -Value "0" -Encoding ASCII }

function Read-HttpRequest([System.Net.Sockets.NetworkStream]$stream) {
    $buf = New-Object byte[] 65536
    $ms = New-Object System.IO.MemoryStream
    while ($ms.Length -lt 65536) {
        $n = $stream.Read($buf, 0, $buf.Length)
        if ($n -le 0) { break }
        $ms.Write($buf, 0, $n)
        $s = [System.Text.Encoding]::ASCII.GetString($ms.ToArray())
        if ($s.Contains("`r`n`r`n")) { break }
    }
    return [System.Text.Encoding]::ASCII.GetString($ms.ToArray())
}

function Send-BodyRange([System.Net.Sockets.NetworkStream]$stream, [string]$file,
                        [long]$offset, [long]$count, [long]$dropAfter) {
    # Streams $count bytes from $file starting at $offset. Returns $false
    # when the transfer was deliberately aborted after $dropAfter bytes.
    # With dropAfter set, chunks are capped at the drop point so even tiny
    # test files are interrupted mid-body (never sent to completion).
    $fs = [System.IO.File]::OpenRead($file)
    try {
        [void]$fs.Seek($offset, [System.IO.SeekOrigin]::Begin)
        $buf = New-Object byte[] (1MB)
        $sent = [long]0
        while ($sent -lt $count) {
            $toRead = [Math]::Min([long]$buf.Length, $count - $sent)
            if ($dropAfter -gt 0) { $toRead = [Math]::Min($toRead, $dropAfter - $sent) }
            if ($toRead -le 0) { break }
            $n = $fs.Read($buf, 0, [int]$toRead)
            if ($n -le 0) { break }
            $stream.Write($buf, 0, $n)
            $stream.Flush()
            $sent += $n
            if ($dropAfter -gt 0 -and $sent -ge $dropAfter) { return $false }
        }
        return $true
    } finally {
        $fs.Close()
    }
}

function Send-Text([System.Net.Sockets.NetworkStream]$stream, [string]$statusLine,
                   [string]$extraHeaders, [string]$body) {
    $hdr = "$statusLine`r`n"
    if ($extraHeaders) { $hdr += $extraHeaders }
    if ($body) { $hdr += "Content-Length: $(([System.Text.Encoding]::ASCII.GetByteCount($body)))`r`nConnection: close`r`n`r`n$body" }
    else {
        # Do not append a second Content-Length when the caller set one
        # (a duplicate header would make clients read the wrong length).
        if ($extraHeaders -notmatch "Content-Length") {
            $hdr += "Content-Length: 0`r`n"
        }
        $hdr += "Connection: close`r`n`r`n"
    }
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($hdr)
    $stream.Write($bytes, 0, $bytes.Length)
    $stream.Flush()
}

while ($true) {
    $client = $null
    try {
        $client = $listener.AcceptTcpClient()
        $client.ReceiveTimeout = 10000
        $client.SendTimeout = 10000
        $stream = $client.GetStream()

        $raw = Read-HttpRequest $stream
        if (-not $raw) { continue }
        $lines = $raw -split "`r`n"
        $reqLine = $lines[0]
        $parts = $reqLine -split " "
        if ($parts.Count -lt 2) { continue }
        $method = $parts[0].ToUpper()
        $target = $parts[1]

        $headers = @{}
        foreach ($line in ($lines | Select-Object -Skip 1)) {
            if ($line -match "^([^:]+):\s*(.*)$") { $headers[$matches[1].ToLower()] = $matches[2] }
        }

        # Split route/filename/query
        $pathOnly = $target
        $query = ""
        if ($target.Contains("?")) {
            $idx = $target.IndexOf("?")
            $pathOnly = $target.Substring(0, $idx)
            $query = $target.Substring($idx + 1)
        }
        $queryParams = @{}
        foreach ($kv in ($query -split "&")) {
            if ($kv -match "^([^=]+)=(.*)$") { $queryParams[$matches[1]] = $matches[2] }
        }
        $seg = $pathOnly.TrimStart("/") -split "/"
        $route = if ($seg.Count -gt 0) { $seg[0].ToLower() } else { "" }
        $fileName = ""
        if ($seg.Count -gt 1) { $fileName = [System.IO.Path]::GetFileName($seg[$seg.Count - 1]) }

        $rangeHeader = "none"
        if ($headers.ContainsKey("range")) { $rangeHeader = $headers["range"] }

        $status = 0
        $servedBytes = 0

        if ($route -in @("404", "500")) {
            $status = if ($route -eq "404") { 404 } else { 500 }
            Send-Text $stream "HTTP/1.1 $status Test" "" "odryss-test-server error"
            $servedBytes = 0
        }
        else {
            $file = Join-Path $ServeDir $fileName
            if (-not $fileName -or -not (Test-Path $file)) {
                $status = 404
                Send-Text $stream "HTTP/1.1 404 Not Found" "" "no such file"
            }
            else {
                $fileLen = (Get-Item $file).Length
                $etag = '"odryss-test-etag-v1"'
                if ($route -eq "changedetag") { $etag = '"odryss-test-etag-v2"' }
                $acceptRanges = ($route -ne "noranges")

                if ($method -eq "HEAD") {
                    $hdrs = "Content-Length: $fileLen`r`nETag: $etag`r`n"
                    if ($acceptRanges) { $hdrs += "Accept-Ranges: bytes`r`n" }
                    Send-Text $stream "HTTP/1.1 200 OK" $hdrs ""
                    $status = 200
                    $servedBytes = 0
                }
                elseif ($method -ne "GET") {
                    $status = 405
                    Send-Text $stream "HTTP/1.1 405 Method Not Allowed" "" "GET/HEAD only"
                }
                else {
                    $dropAfter = [long]0
                    if ($route -eq "dropafter" -and $queryParams.ContainsKey("bytes")) {
                        $dropAfter = [long]$queryParams["bytes"]
                    }
                    if ($route -eq "flaky") {
                        $failFirst = 1
                        if ($queryParams.ContainsKey("failfirst")) { $failFirst = [int]$queryParams["failfirst"] }
                        $count = [int](Get-Content $flakyCountFile -ErrorAction SilentlyContinue)
                        $count = $count + 1
                        Set-Content -Path $flakyCountFile -Value "$count" -Encoding ASCII
                        if ($count -le $failFirst) { $dropAfter = [Math]::Max(1, [long]($fileLen / 2)) }
                    }

                    if ($route -eq "hang") {
                        $hdrs = "Content-Length: $fileLen`r`nETag: $etag`r`nAccept-Ranges: bytes`r`n"
                        Send-Text $stream "HTTP/1.1 200 OK" $hdrs ""
                        $status = 200
                        Start-Sleep -Seconds 120
                        $servedBytes = 0
                    }
                    else {
                        $rangeStart = [long]-1
                        $rangeEnd = [long]-1
                        if ($rangeHeader -ne "none" -and $rangeHeader -match '^bytes=(\d+)-(\d*)') {
                            $rangeStart = [long]$matches[1]
                            if ($matches[2] -ne "") { $rangeEnd = [long]$matches[2] }
                        }

                        # RFC 7233 If-Range: when the client's stored entity
                        # no longer matches, serve the whole file again.
                        $useRange = ($acceptRanges -and $rangeStart -ge 0 -and $rangeStart -lt $fileLen)
                        if ($useRange -and $headers.ContainsKey("if-range")) {
                            if ($headers["if-range"] -ne $etag) { $useRange = $false }
                        }
                        if ($useRange) {
                            $end = $fileLen - 1
                            if ($rangeEnd -ge 0 -and $rangeEnd -lt $end) { $end = $rangeEnd }
                            $count = $end - $rangeStart + 1
                            $hdrs = "Content-Length: $count`r`nETag: $etag`r`nAccept-Ranges: bytes`r`n"
                            $hdrs += "Content-Range: bytes $rangeStart-$end/$fileLen`r`n"
                            Send-Text $stream "HTTP/1.1 206 Partial Content" $hdrs ""
                            $ok = Send-BodyRange $stream $file $rangeStart $count $dropAfter
                            $status = 206
                            if ($ok) { $servedBytes = $count } else { $servedBytes = $dropAfter }
                        }
                        elseif ($rangeStart -ge $fileLen -and $rangeStart -ge 0 -and $acceptRanges) {
                            $status = 416
                            Send-Text $stream "HTTP/1.1 416 Range Not Satisfiable" `
                                "Content-Range: bytes */$fileLen`r`n" ""
                        }
                        else {
                            $hdrs = "Content-Length: $fileLen`r`nETag: $etag`r`n"
                            if ($acceptRanges) { $hdrs += "Accept-Ranges: bytes`r`n" }
                            Send-Text $stream "HTTP/1.1 200 OK" $hdrs ""
                            $ok = Send-BodyRange $stream $file 0 $fileLen $dropAfter
                            $status = 200
                            if ($ok) { $servedBytes = $fileLen } else { $servedBytes = $dropAfter }
                        }
                    }
                }
            }
        }

        try {
            Add-Content -Path $LogFile -Value "$method $pathOnly Range=$rangeHeader -> $status ($servedBytes bytes)" -Encoding UTF8
        } catch { }
    } catch {
        try { Add-Content -Path $LogFile -Value "SERVER-ERROR: $($_.Exception.Message)" -Encoding UTF8 } catch { }
    } finally {
        if ($client) { try { $client.Close() } catch { } }
    }
}
