# ODRYSS Auto-Updater

ODRYSS can check GitHub Releases for newer versions, download them,
cryptographically verify them, and install them after a graceful restart —
without the user touching a terminal.

This document explains how it works. For the release process see
[RELEASING.md](RELEASING.md); for the security model see
[UPDATE_SECURITY.md](UPDATE_SECURITY.md).

## What the user sees

| Surface | Behaviour |
| --- | --- |
| Menu → **Check for updates…** | Triggers a manual check and opens Settings. |
| Toolbar **update pill** | Orange "Update X available" / green "Update X ready" button when an update exists (hidden by "Remind me later" until the next start). |
| Settings → **Updates** | Channel (Stable/Beta), auto-check, auto-download, notification toggles. |
| Settings → **About ODRYSS** | Installed version, last check, one-click *Check for updates*, live status: available → downloading (progress bar, cancel) → staged → *Restart and update* → confirmation after the update. |

Defaults: automatic checks **on** (15 s after launch, then every 6 h,
self-throttled to at most one network check per 30 min), automatic download
**off**, banner **on**, channel **stable**. Nothing is ever installed while
you browse — installation happens only after you click *Restart and update*.

## Architecture

```
ui/chrome, ui/settings            (TypeScript UI)
      │  odrssQuery bridge (CefMessageRouter)
      ▼
src/bridge/bridge_api.cpp         updater.* methods ── settings.set (channel)
      ▼
src/update/update_service.cpp     state machine + cache + task file
      │                            (platform-neutral, CEF-free)
      ├─ semver / update_manifest / release_selector / url_guard
      │        pure logic, unit-tested (tests/unit/test_update.cpp)
      ▼
src/update/update_platform_win.cpp WinHTTP(Schannel) + SHA-256(BCrypt)
                                   + detached process spawn
      ▼
scripts/apply_update.ps1           EXTERNAL applier: waits for browser exit,
                                   swaps files, health-checks, rolls back
```

Every state change is broadcast to open UI surfaces as an
`updater.state` event (`BridgeEvents`), so all windows see the pill change
live. The service is owned by `AppContext` and destroyed before the settings
service it reads from.

## Update check flow

1. `UpdateService::CheckNow` (auto) is throttled by `<user_dir>/update/cache.json`:
   no network check more often than every 30 minutes, and a successful check
   result is reused for 6 hours. Manual checks always run.
2. The service fetches `https://api.github.com/repos/<owner>/<repo>/releases`
   (public, **unauthenticated** — no tokens are embedded anywhere).
3. `release_selector` filters the feed:
   - drafts are ignored;
   - **stable** channel: only non-prerelease tags `vMAJOR.MINOR.PATCH`;
   - **beta** channel: prereleases (`v1.2.3-beta.N`) and full releases;
   - the release must carry the three expected assets
     (`odryss-windows-x64-<tag>.zip`, `update-manifest.json`, `checksums.txt`);
   - all asset URLs must pass the URL allow-list (below);
   - the highest version that is **newer** than the installed one wins
     (semver precedence, `1.10.0 > 1.9.0`).
4. GitHub rate limiting (HTTP 403/429), 404s and network failures map to
   plain-language errors and never crash the browser; offline machines simply
   show the cached state.

## Download and verification flow

1. `update-manifest.json` is downloaded and parsed strictly. Every field is
   validated (see `UpdateManifest::ParseAndValidate`): product, version must
   be a valid semver **newer** than the installed one, channel must match,
   platform must be `windows-x64`, `minimumUpdaterVersion` must be satisfied,
   `installerUrl` must pass the allow-list, `installerSha256` must be 64 hex
   digits. Any failure aborts with a reason — nothing partial is ever used.
2. The manifest's `installerUrl` must be **exactly** the package asset URL
   that was selected from the release feed. A manifest pointing somewhere
   else is treated as tampering.
3. The zip is streamed to `<user_dir>/update/odryss-<version>.zip` via
   WinHTTP with default TLS certificate validation, writing to a `.part`
   file that is renamed only on success (3 attempts, cancellable, 2 GB cap).
   SHA-256 is computed while streaming.
4. The computed hash must match the manifest hash **and** the matching line
   of `checksums.txt`. On any mismatch the file is deleted and the state
   returns to `failed` with an explanatory message.
5. The hash is re-verified from disk at install time (before the task file
   is written).

## Installation flow (the safe part)

A running browser can never overwrite its own `odryss.exe`/`odryss.dll`.
Therefore the swap is done by a separate, detached helper:

1. *Restart and update* → the service writes
   `<user_dir>/update/install-task.json` (version, PID, install dir, package
   path, SHA-256, health timeout) and spawns
   `apply_update.ps1` **detached** (`CreateProcessW`, CREATE_NO_WINDOW).
2. The browser closes all windows gracefully and exits.
3. `apply_update.ps1` (PowerShell 5.1-compatible, fully logged to
   `<user_dir>/update/apply-update.log`):
   - re-validates the task file and re-hashes the package;
   - waits up to 60 s for the browser process to exit — if the user kept
     browsing, it aborts **without touching anything** and the staged update
     simply stays available;
   - extracts the zip into a staging directory with per-entry zip-slip
     checks (`..`, absolute paths, drive letters, alternate streams, size
     caps);
   - validates the staged layout (odryss.exe, libcef.dll, pak files,
     `ui/start/index.html`, non-empty `locales/`);
   - moves the current installation files into `<updateDir>/backup-<stamp>`,
     moves the staged files in, and restores any pre-existing files that are
     not part of the package;
   - clears stale `health-ok`, writes `install-pending`, relaunches the new
     build;
   - **health check**: the new build writes `<updateDir>/health-ok` once its
     database and services are up (`UpdateService::NoteHealthyStartup`).
     If the marker does not appear within the timeout (or the new process
     dies), the helper kills the new process, restores the backup, relaunches
     the previous build and writes `<updateDir>/last-error.txt`.
4. On success the helper deletes the backup, the package and the task file
   and writes `<updateDir>/last-success.txt`.

### User data

User data (profiles, bookmarks, history, cookies, extensions, favicons,
settings) lives in `%LOCALAPPDATA%\ODRYSS` — **outside** the installation
directory — and is never touched by the update. The updater additionally
preserves any non-package files found in the install directory.

## Where things live

| File | Purpose |
| --- | --- |
| `<user_dir>/update/cache.json` | last check/success timestamps, last known result |
| `<user_dir>/update/odryss-<ver>.zip` | verified staged package |
| `<user_dir>/update/install-task.json` | hand-off between app and applier |
| `<user_dir>/update/apply-update.log` | applier log (send this with bug reports) |
| `<user_dir>/update/last-error.txt` | reason of the last failed install/rollback |
| `<user_dir>/update/last-success.txt` | version + timestamp of the last successful update |
| `<user_dir>/update/backup-*/` | exists only during an install |

## Platform support

Automatic updates are implemented for **Windows x64**. The pure logic
(semver, manifest, release selection, URL allow-list) is platform-neutral
and unit-tested everywhere; on Linux the platform layer reports
"not supported" and the UI says so honestly instead of pretending.

## Troubleshooting

| Symptom | Where to look |
| --- | --- |
| "update check failed: network unreachable" | proxy/firewall; the updater uses the system proxy through WinHTTP |
| "GitHub API rate limit reached" | shared IP exhausted the anonymous API budget; retry later (the cache also reduces calls) |
| "checksum mismatch" | a corrupted or tampered download; it was deleted automatically — press *Try again* |
| "manifest rejected: …" | the release asset set is inconsistent; re-run the release workflow |
| Update rolled back | `<user_dir>/update/apply-update.log` + `last-error.txt` contain the applier's exact steps |
| Stuck "staged" | install-task.json exists but the applier never ran; restart the browser and press *Restart and update* again |
