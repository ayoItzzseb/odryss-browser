# ODRYSS - compiles the TypeScript UI to JavaScript (requires Node.js).
# The compiled .js files are committed to the repository, so this step is
# only needed after editing ui/**/*.ts.
#
# v0.9.3 fixes:
#   * Windows PowerShell 5.1: native-command stderr that is redirected
#     (2>$null) becomes an ErrorRecord, and with $ErrorActionPreference =
#     "Stop" the first line TERMINATES the script. npm's "deprecated" WARN
#     line therefore killed the whole bootstrap at step 3/5. All native
#     calls now run with a scoped ErrorActionPreference=Continue and are
#     judged by $LASTEXITCODE instead.
#   * 'npx --yes tsc' resolves the deprecated 'tsc' shim package (2.0.4,
#     from 2017). The real compiler lives in 'typescript', so npx is given
#     '-p typescript@5' explicitly.
$ErrorActionPreference = "Stop"
$root = Join-Path $PSScriptRoot ".."

function Invoke-NativeText {
    # Runs a native command safely under Windows PowerShell 5.1 (see header).
    # Returns merged stdout+stderr as text; $LASTEXITCODE is the real result.
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$ArgumentList = @()
    )
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $output = & $FilePath @ArgumentList 2>&1
        $rc = $LASTEXITCODE
        return , [pscustomobject]@{ Text = (($output | Out-String).Trim()); ExitCode = $rc }
    } finally {
        $ErrorActionPreference = $prev
    }
}

$npx = (Get-Command npx.cmd -ErrorAction SilentlyContinue)
if (-not $npx) { $npx = (Get-Command npx -ErrorAction SilentlyContinue) }
if (-not $npx) {
    Write-Warning "npx is not available. Install Node.js from https://nodejs.org"
    Write-Warning "Continuing with the committed JavaScript output."
    exit 0
}

Write-Host "Resolving the TypeScript compiler (npx -p typescript@5)..."
$probe = Invoke-NativeText -FilePath $npx.Source -ArgumentList @("--yes", "-p", "typescript@5", "tsc", "--version")
if ($probe.ExitCode -ne 0 -or -not $probe.Text) {
    Write-Warning "TypeScript is not available (npx exit $($probe.ExitCode)). Install Node.js, then: npm install -g typescript"
    Write-Warning "Continuing with the committed JavaScript output."
    exit 0
}
$tsVersion = ($probe.Text -split "`n" | Select-Object -Last 1).Trim()
Write-Host "Building UI with $tsVersion..."

# One-time note: the first npx run downloads the typescript package.
Push-Location $root
$build = Invoke-NativeText -FilePath $npx.Source -ArgumentList @("--yes", "-p", "typescript@5", "tsc", "-p", "tsconfig.json")
Pop-Location
if ($build.ExitCode -ne 0) {
    Write-Host ""
    Write-Host "TypeScript compiler errors:" -ForegroundColor Yellow
    Write-Host $build.Text
    Write-Host ""
    exit 1
}
Write-Host "UI compiled (ui/**/*.js regenerated)."
