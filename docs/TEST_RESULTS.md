# Test results and release checks

## v0.9.15 pre-release validation (2026-12-22)

| Check | Result |
| --- | --- |
| UI regression suite | `cd tests/ui && npm ci && npm test` — 11 passed, 0 failed. |
| TypeScript | `npx --yes --package typescript@5.9.3 tsc --noEmit -p tsconfig.json` — exit code 0. |
| Focused native regressions | Compiled with `g++` on Linux — 4 passed, 0 failed: HTTP path confinement and bounded shutdown, plus three Signal process tests including child-exit notification. |
| Follow-up HTTP/path regression after the launch-fix edits | Compiled with `g++ -std=c++17 -Wall -Wextra -Werror` — 1 passed, including a non-ASCII UTF-8 UI-root path on Linux. Windows-specific UTF-16 branches remain pending CI. |
| UI dependency audit | `npm audit --audit-level=high` — 0 vulnerabilities after updating jsdom to 27.3.0. |
| Diff validation | `git diff --check` — passed. |

## Current project verification (2026-12-25)

| Check | Result |
| --- | --- |
| UI regression suite | `cd tests/ui && npm test` — 11 passed, 0 failed. |
| TypeScript | `npx --yes --package typescript@5.9.3 tsc --noEmit -p tsconfig.json` — exit code 0. |
| UI dependency audit | `npm audit --audit-level=high` — 0 vulnerabilities. |
| Windows build, native tests, and package | [Workflow 51140583022](https://github.com/ayoItzzseb/odryss-browser/actions/runs/51140583022), commit `e311176` — build and package passed; 73 native tests passed. |
| Installed Setup/updater E2E | [Workflow 51138850997](https://github.com/ayoItzzseb/odryss-browser/actions/runs/51138850997) — failed 5 of 28 checks; see the detailed launch/rollback evidence below. |
| Linux native build in this sandbox | Not run: CMake is unavailable, and the fetched CEF/SQLite dependencies are absent. The sandbox therefore cannot verify native Linux compilation or desktop launch. |

Source review found that `MainWindow::CanClose` records an incoming close request and accepts it; it does not initiate the close. The only explicit application close calls are user-interface actions and a successful updater-install action, neither of which explains the initial pre-navigation CI close. The trigger remains unknown; Windows-version and local app/CEF logs are still needed.

After the installed v0.9.15 Setup test was reported to finish without a visible
window, review found that the earlier updater E2E replaced the installed files
before it tested relaunch; it never launched the untouched installer payload.
The follow-up now launches that original payload from a non-ASCII install path,
checks required CEF files, and waits for the internal chrome main-frame load
marker.
The first Windows run was blocked by the packaging-list error below. After that
was corrected, the workflow reached the real installer/updater gate.
The first rerun, [workflow 51133291607](https://github.com/ayoItzzseb/odryss-browser/actions/runs/51133291607), reached packaging but stopped because the pinned CEF payload does not ship `snapshot_blob.bin`; it did not reach the installer test. That file remains copied when present but is no longer treated as required.
The corrected run, [workflow 51134885497](https://github.com/ayoItzzseb/odryss-browser/actions/runs/51134885497), passed the Windows build, unit tests, package, and Inno Setup build. The installed-Setup updater test failed 2 of 28 checks: the untouched install exited with code 0 after CEF initialization and window creation/destruction but never logged the main-frame load marker; after the updater swapped in v0.9.16 test files, the relaunch did not produce the expected internal-page health marker. The other 26 updater checks passed. CI therefore stopped before generating assets or refreshing the release.
The follow-up tightens updater health confirmation to require HTTP 200 from the chrome UI main frame, logs window/browser/load/resource failures, and requires the chrome entry page plus its direct CSS/JavaScript assets in all package gates. On failure, CI preserves the app, CEF, and updater logs as a short-retention artifact. UI tests (11/11), TypeScript, and `git diff --check` pass locally.

[Workflow 51138850997](https://github.com/ayoItzzseb/odryss-browser/actions/runs/51138850997) passed build, native tests, package, and Inno Setup compilation, but its installed-Setup/updater test failed 5 of 28 checks (23 passed). The untouched installed app initialized CEF and created the native window and chrome UI browser, then received `window: close requested` and exited with code 0 before any chrome main-frame load event. The same immediate-close sequence occurred after the v0.9.16 test update and again after rollback relaunched the previous version. The five failed assertions were the untouched install's start-page load, updater helper success, `UPDATE COMPLETE`, `last-success.txt`, and the relaunched browser's health marker. The updater did apply the test package, detect that UI health was absent, restore the previous files, and relaunch them; therefore rollback protection is demonstrated, but a successful update is not.

The run uploaded the `updater-diagnostics-v0.9.15` artifact, linked from the workflow. Its app logs show no main-frame load start, load completion, or HTTP/resource error before the close. CEF output contains a GPU-overlay `ERROR` plus OAuth-client and Aura-layer warnings, with no logged fatal error; these messages do not establish the cause of the close. The trigger remains undiagnosed pending logs from the user's Windows installation.

After the user's authorization to return it to draft, GitHub reports release ID `493103073` for `v0.9.15` as `isDraft=true`. GitHub retains the former `published_at=2026-12-22T17:44:41Z` metadata. Its five existing assets were last updated at 15:46 UTC, before this session; changing the release status did not modify them, and the user directed that they remain untouched. They have not been verified against the current tag target.

The installed-app launch and updater health test remain failed, so do not treat v0.9.15 as release-ready until the Windows launch-health gate passes and the release assets are separately reviewed and refreshed with authorization. The published v0.9.13 and v0.9.14 releases remain untouched.

## v0.9.13 release verification

[Release workflow 50893879646](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50893879646) completed successfully for commit `2486bae`. The Windows Release build passed, the native suite reported 71 passed and 0 failed, and packaging, manifest signing, and draft creation succeeded.

The [ODRYSS v0.9.13 release](https://github.com/ayoItzzseb/odryss-browser/releases/tag/v0.9.13) is now published with its original four update assets: the Windows package, checksums, update manifest, and detached signature. Live Signal account linking still requires a manual check with `signal-cli` installed and a Signal phone account available.

## v0.9.14 release verification (published)

[Release workflow 50921354535](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50921354535) completed successfully for tag `v0.9.14` at commit `4988673`. The Windows build passed all 71 native tests, and Inno Setup compiled the per-user installer.

The installed-app updater test passed all 24 checks. It silently installed Setup.exe into an isolated per-user directory, accepted and hash-verified a signed update, rejected tampered or invalid-signature cases, applied the package, relaunched ODRYSS, and confirmed the health marker.

The [published ODRYSS v0.9.14 release](https://github.com/ayoItzzseb/odryss-browser/releases/tag/v0.9.14) contains five assets: Setup.exe, the updater ZIP, checksums, the manifest, and its detached signature. `checksums.txt` includes SHA-256 entries for both downloads. The published v0.9.13 release remains unchanged.

Audit snapshot: repository commit `8197668` (`v0.9.11`), checked on 2026-12-21. The messaging design/status note from that snapshot predates the v0.9.13 messaging implementation; see [MESSAGING_INTEGRATION.md](MESSAGING_INTEGRATION.md) for current scope and manual-validation guidance.

## Earlier verification snapshot (2026-12-21)

| Check | Result |
| --- | --- |
| UI regression suite (rerun after release-preparation edits) | `cd tests/ui && npm ci && npm test` — 10 passed, 0 failed. jsdom printed its expected “navigation not implemented” warning during a simulated link click; the test completed successfully. |
| TypeScript type check (rerun after release-preparation edits) | `npx --yes --package typescript@5.9.3 tsc --noEmit -p tsconfig.json` — exit code 0. |
| GitHub Actions Windows build on the audited commit | [Build run 50585657785](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50585657785) — completed successfully; native unit tests reported 67 passed, 0 failed; portable package completed. |
| GitHub Actions release pipeline for `v0.9.11` | [Release run 50586185408](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50586185408) — build, 67 unit tests, package, signed manifest, and draft-release creation all succeeded. The draft has the Windows zip, checksum, manifest, and detached signature. |

## Historical v0.9.12 release-draft verification

The following record reflects the v0.9.12 draft audit at the time; its status and remaining-check list are not current release guidance.

[Final workflow run 50854271788](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50854271788) completed successfully. Its Windows build and package steps passed, and the native suite reported 67 passed, 0 failed. The workflow refreshed the unpublished `v0.9.12` draft using source commit `27a5918`; the tag points to `b6eedc9`. The later source changes are limited to release-note encoding and workflow handling.

The draft contains all four required assets. The downloaded zip's `version.txt` is `0.9.12`. Its SHA-256 matches both the manifest and `checksums.txt`. The manifest parses as UTF-8, preserves the em dash in its release notes, and its detached Ed25519 signature verifies against the pinned repository public key. GitHub still reports the release as a draft; it has not been published.

The sandbox did not contain the fetched CEF and SQLite dependencies or a Windows toolchain. The native Windows build, C++ test binary, package scripts, updater/crash end-to-end scripts, and Windows GUI checklist were therefore not rerun locally.

## Historical pre-publication checklist for v0.9.12

- Run `scripts\test-updater.ps1` and `scripts\test-crash.ps1` on the Windows release build. Retain their full output and confirm the expected checks pass.
- Complete [MANUAL_TESTS.md](../tests/manual/MANUAL_TESTS.md), especially startup, permissions, private-window storage, downloads, updater, and clean shutdown.
- If Linux support is in scope for this release, build and run the CEF app on a supported Linux desktop; that path was not exercised here.
- Review the draft in GitHub and publish it manually only after those checks. The release remains a draft until a maintainer chooses **Publish**.
- At that time, messaging validation had not been completed. The features later shipped in v0.9.13; consult the current [messaging validation note](MESSAGING_INTEGRATION.md).

## GitHub release state at the initial audit

At the initial audit, GitHub had a published `v0.9.11` release with no assets and a separate `ODRYSS v0.9.11` draft containing all four signed assets. The release workflow itself succeeded. The documented release pipeline creates a draft; it does not publish it. The release tag should be incremented for a new draft rather than reusing `v0.9.11`.
