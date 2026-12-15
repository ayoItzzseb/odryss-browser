# ODRYSS - publishes this folder to the GitHub repository.
#
# Run once from the repo root after extracting the source zip:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\push-to-github.ps1
#
# Git asks you to log in with your browser (GitHub credential manager) the
# first time. --Force replaces the remote repository content with this folder.
param(
    [string]$RepoUrl = "https://github.com/ayoItzzseb/odryss-browser.git",
    [string]$Branch = "main"
)

$ErrorActionPreference = "Stop"

if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Write-Host ""
    Write-Host "  Git is not installed. Download it here (default options are fine):" -ForegroundColor Yellow
    Write-Host "    https://git-scm.com/download/win"
    Write-Host ""
    exit 1
}

$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $root

if (-not (Test-Path (Join-Path $root "src\app\main_win.cpp"))) {
    Write-Error "This does not look like the full ODRYSS source tree (src\ missing). Run from the extracted source zip root."
}

Write-Host "Publishing $root -> $RepoUrl (branch $Branch)"
if (-not (Test-Path (Join-Path $root ".git"))) {
    git init
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
git add -A
if ($LASTEXITCODE -ne 0) { exit 1 }
git -c user.name="ayoItzzseb" -c user.email="ayoItzzseb@users.noreply.github.com" `
    commit -m "ODRYSS v0.9.5 - SDK discovery repair for VS 2026 (both Windows Kits locations, KitsRoot10 fix, probe trace)"
if ($LASTEXITCODE -ne 0) {
    # Nothing new to commit is fine.
    Write-Host "Nothing new to commit."
}

# PS 5.1: redirected native stderr becomes a terminating error under
# $ErrorActionPreference=Stop - scope it to Continue and judge by exit code.
$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
try { $existing = @(git remote 2>$null) } finally { $ErrorActionPreference = $prevEap }
if ($existing -contains "origin") {
    git remote set-url origin $RepoUrl
} else {
    git remote add origin $RepoUrl
}

# --force is intended: this script publishes the local snapshot as the
# repository content (the remote only holds seed commits created earlier).
git push -u origin "${Branch}:$Branch" --force
if ($LASTEXITCODE -ne 0) {
    Write-Host ""
    Write-Host "  Push failed. The most common cause is GitHub authentication:" -ForegroundColor Yellow
    Write-Host "  a browser window should have opened - log in there. If the window"
    Write-Host "  did not open, run:  git config --global credential.helper manager"
    Write-Host "  then retry this script. Also check that the repo exists and you"
    Write-Host "  have write access: $RepoUrl"
    Write-Host ""
    exit 1
}

Write-Host ""
Write-Host "Published. Your repository: https://github.com/ayoItzzseb/odryss-browser"
Write-Host "From now on, clone it anywhere with:"
Write-Host "  git clone $RepoUrl"
