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
      ├─ ed25519 + update_key (pinned key, vendored TweetNaCl)
      │        manifest signature verified before parsing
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
   - the release must carry the four expected assets
     (`odryss-windows-x64-<tag>.zip`, `update-manifest.json`,
     `update-manifest.json.sig`, `checksums.txt`); a release without the
     detached signature asset is ignored completely (fail closed);
   - all asset URLs must pass the URL allow-list (below);
   - the highest version that is **newer** than the installed one wins
     (semver precedence, `1.10.0 > 1.9.0`).
4. GitHub rate limiting (HTTP 403/429), 404s and network failures map to
   plain-language errors and never crash the browser; offline machines simply
   show the cached state.

## Download and verification flow

1. `update-manifest.json` and `update-manifest.json.sig` are downloaded and
   **the signature is checked over the exact manifest bytes before the manifest
   is parsed** (Ed25519, pinned public key compiled into the browser — see
   below). A bad or missing signature rejects the release immediately; the
   manifest is never interpreted at all.
2. The manifest is then parsed strictly. Every field is validated (see
   `UpdateManifest::ParseAndValidate`): product, version must be a valid semver
   **newer** than the installed one, channel must match, platform must be
   `windows-x64`, `minimumUpdaterVersion` must be satisfied, `installerUrl`
   must pass the allow-list, `installerSha256` must be 64 hex digits. Any
   failure aborts with a reason — nothing partial is ever used.
3. The manifest's `installerUrl` must be **exactly** the package asset URL
   that was selected from the release feed. A manifest pointing somewhere
   else is treated as tampering.
4. The zip is streamed to `<user_dir>/update/odryss-<version>.zip` via
   WinHTTP with default TLS certificate validation, writing to a `.part`
   file that is renamed only on success (3 attempts, cancellable, 2 GB cap).
   SHA-256 is computed while streaming.
5. The computed hash must match the manifest hash **and** the matching line
   of `checksums.txt`. On any mismatch the file is deleted and the state
   returns to `failed` with an explanatory message.
6. The hash is re-verified from disk at install time (before the task file
   is written).

## Signed manifests (Ed25519)

A SHA-256 hash only proves the download matches the manifest; it does not prove
who wrote the manifest. The manifest is therefore signed with **Ed25519** and
the client only trusts signatures made by one key whose 32-byte public key is
compiled into the binary (`src/update/update_key.cpp`):

```
decb2a62e5beaf6200328d35fcb08a6ec4d89615f7b2c535e12b64b7bea0f57d
```

- **Private key:** lives outside the repository. CI reads it from the
  `ODRYSS_SIGNING_KEY` repository secret (base64 of the key file) and deletes
  the temporary file after signing. Anyone with the key can sign a manifest;
  nobody without it can produce one this client accepts — even with push access
  to the repository.
- **Signature asset:** `update-manifest.json.sig`, a small text file (optional
  `#` comments, one base64 line holding the 64-byte signature). It signs the
  manifest file **exactly as published** (byte for byte).
- **Keys and crypto:** `src/update/ed25519.cpp` wraps the public-domain
  TweetNaCl implementation vendored in `third_party/tweetnacl/` (no OpenSSL or
  other runtime dependency). Key files are text (`secret-hex:` 128 hex chars =
  32-byte seed + 32-byte public key, or `public-hex:` 64 hex chars) and
  interoperate with RFC 8032 / OpenSSL keys.
- **Tooling:** `odryss_sign` (`src/tools/odr_sign.cpp`, built to
  `build/tools/Release/odryss_sign.exe`):

  ```
  odryss_sign keygen <secret.key> <public.key>
  odryss_sign sign   <secret.key> <manifest.json> <manifest.json.sig>
  odryss_sign verify <public.key> <manifest.json> <manifest.json.sig>
  ```

  `scripts/make_update_manifest.ps1` calls it for you when given
  `-SignKeyFile` (or `ODRYSS_SIGNING_KEY_FILE`); signing is mandatory and an
  unsigned manifest is never written. `scripts/test-updater.ps1` uses the same
  tool with a throwaway key.

The client-side verification runs in `UpdateService::CheckNow`: the manifest
bytes are fetched, matched against the pinned key (or the test-mode override,
below), and only then handed to the JSON parser. See
[UPDATE_SECURITY.md](UPDATE_SECURITY.md) for the threat model and what happens
if the signing key leaks.

## Testing the updater (offline, end to end)

You do **not** need a GitHub release (or an internet connection) to exercise
the complete production path. `scripts/test-updater.ps1` drives the real
configuration, HTTP client, release selector, Ed25519 verifier, manifest
validator, downloader, applier and relaunch against a loopback server:

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-updater.ps1
```

What it does (requires a prior build; nothing else):

1. generates a throwaway Ed25519 key with `odryss_sign`;
2. builds a tiny local "next release" (the real portable runtime, zipped) and
   signs its `update-manifest.json` with `make_update_manifest.ps1`;
3. serves the feed and assets from `http://127.0.0.1:<port>` using
   `odryss_update_probe --serve`, in the exact GitHub API JSON shape;
4. runs `odryss_update_probe --check` (same code as the browser) for:
   genuine signed release → accepted and downloaded; **tampered manifest →
   rejected by the signature check**; **missing `.sig` asset → release
   ignored**; **unreachable `.sig` → fail closed**; **wrong public key →
   rejected**; installed version equal to the release → up to date;
5. stages the verified package for the real `apply_update.ps1`, which swaps
   the files in a portable install copy, relaunches the real ODRYSS browser
   and verifies that the internal chrome UI main frame loads before the health
   marker, `last-success.txt` and swapped files are accepted (the test then
   closes the relaunched browser). If the UI never loads, the applier rolls
   back to the previous installation.

`-SkipApply` stops after the verification checks (fast); `-Keep` keeps the
work directory (default `%TEMP%\odryss-updater-test-<timestamp>`, or pass
`-WorkDir <dir>`) for inspection.

Two environment variables exist **only** for this harness and are inert in a
normal run:

| Variable | Effect |
| --- | --- |
| `ODRYSS_UPDATE_TEST=1` | Enables the two test overrides below. |
| `ODRYSS_UPDATE_API_BASE` | Points the updater at a loopback HTTP server (`http://127.0.0.1:<port>` / `http://localhost:<port>`) instead of `https://api.github.com`. Only honored in test mode; the URL allow-list accepts plain `http://` for loopback hosts only in test mode. |
| `ODRYSS_UPDATE_PUBKEY` | Replaces the pinned public key with 64 hex chars (the throwaway test key). Only honored in test mode. |

(`ODRYSS_UPDATE_REPO=owner/name` is a separate, non-test override for staging
repositories; it never relaxes TLS, the URL allow-list or the pinned key.)

### Testing the real GitHub path

To test the real auto-updater with a real published release, follow
[RELEASING.md](RELEASING.md): make sure the `ODRYSS_SIGNING_KEY` secret is set,
push a version tag, review the draft (it carries the four assets including
`update-manifest.json.sig`) and publish it. A running ODRYSS from an older
version then picks it up via *Check for updates* — and refuses it if the
signature does not verify. No build of the browser trusts anything from the
test harness above.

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
| "manifest rejected: …" / "signature …" | the manifest's Ed25519 signature did not verify against the pinned key (wrong key used for the release, or tampered manifest); re-run the release workflow |
| A release is not offered at all | it has no `update-manifest.json.sig` asset, is a draft, is a prerelease on the stable channel, or its version is not newer |
| Update rolled back | `<user_dir>/update/apply-update.log` + `last-error.txt` contain the applier's exact steps |
| Stuck "staged" | install-task.json exists but the applier never ran; restart the browser and press *Restart and update* again |
