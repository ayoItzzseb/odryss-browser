# ============================================================================
# ODRYSS - downloads the EasyList and EasyPrivacy filter lists with
# attribution files (CC BY-SA 3.0 / GPL dual license; attribution required).
#
# v0.9.2: goes through the shared resilient downloader and validates the
# result (size floor + "[Adblock ..." header line) before replacing an
# existing list. Filter lists are an OPTIONAL dependency - a failure here
# is reported as a warning, never a hard error.
# ============================================================================
param(
    [string]$RepoRoot = "",
    # Overridable for the automated tests.
    [array]$Lists = @(
        @{ Name = "easylist.txt";    Url = "https://easylist.to/easylist/easylist.txt" },
        @{ Name = "easyprivacy.txt"; Url = "https://easylist.to/easylist/easyprivacy.txt" }
    )
)

$ErrorActionPreference = "Continue"

if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path }
$repo = $RepoRoot
Import-Module (Join-Path (Join-Path $PSScriptRoot "common") "bootstrap-common.psm1") -Force -DisableNameChecking

$filters = Join-Path $repo "assets/filters"
New-Item -ItemType Directory -Force -Path $filters | Out-Null

function Test-FilterFile([string]$Path) {
    # A real EasyList/EasyPrivacy file starts with an Adblock Plus header
    # line and is hundreds of KB. Anything else is rejected.
    try {
        $item = Get-Item -LiteralPath $Path
        if ($item.Length -lt 20KB) { return $false }
        $reader = [System.IO.StreamReader]::new($Path)
        try {
            $first = $reader.ReadLine()
        } finally { $reader.Close() }
        return ($first -match "^\[Adblock")
    } catch {
        return $false
    }
}

foreach ($list in $Lists) {
    $dest = Join-Path $filters $list.Name
    if (Test-Path -LiteralPath $dest) {
        if (Test-FilterFile $dest) {
            Write-OdryssOk "$($list.Name) already present ($(Get-Item -LiteralPath $dest).Length bytes)"
            continue
        }
        Write-OdryssWarn "$($list.Name) exists but fails validation - re-downloading"
    }
    Write-OdryssInfo "Fetching $($list.Name)..."
    try {
        $tmp = "$dest.download"
        $dl = Invoke-OdryssDownload -Url $list.Url -OutFile $tmp -Methods @("Net", "Iwr", "Curl") `
            -MaxAttemptsPerMethod 2
        if (-not (Test-FilterFile $tmp)) {
            $badSize = 0
            try { $badSize = (Get-Item -LiteralPath $tmp).Length } catch { }
            Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
            throw ("downloaded file failed validation (size/header): {0:N0} bytes" -f $badSize)
        }
        Move-Item -LiteralPath $tmp -Destination $dest -Force
        Write-OdryssOk ("saved {0} ({1:N0} bytes, via {2})" -f $list.Name, (Get-Item -LiteralPath $dest).Length, $dl.Method)
    } catch {
        # Keep any previously downloaded valid list.
        if (Test-Path -LiteralPath $dest) {
            try { Remove-Item -LiteralPath "$dest.download" -Force -ErrorAction SilentlyContinue } catch { }
        }
        Write-OdryssWarn ("{0} download failed: {1} (the browser runs fine without lists)" -f `
            $list.Name, (Get-OdryssFailureDescription $_.Exception))
    }
}

$attribution = @"
EasyList / EasyPrivacy attribution
==================================

The filter lists in this directory are downloaded at build time from
https://easylist.to/ and are Copyright (C) The EasyList authors.

License: Creative Commons Attribution-ShareAlike 3.0 Unported and/or
GNU General Public License (dual licensed by the EasyList authors).
https://easylist.to/pages/licence.html

Required attribution when redistributed:
  "The EasyList authors (https://easylist.to/)"

EasyList:    https://easylist.to/easylist/easylist.txt
EasyPrivacy: https://easylist.to/easylist/easyprivacy.txt
"@
Set-Content -Path (Join-Path $filters "ATTRIBUTION.txt") -Value $attribution -Encoding UTF8
Write-OdryssInfo "Attribution file written."
