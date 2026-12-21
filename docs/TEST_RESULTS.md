# Test results and release checks

## v0.9.13 release verification

[Release workflow 50893879646](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50893879646) completed successfully for commit `2486bae`. The Windows Release build passed, the native suite reported 71 passed and 0 failed, and packaging, manifest signing, and draft creation succeeded.

The [ODRYSS v0.9.13 release](https://github.com/ayoItzzseb/odryss-browser/releases/tag/v0.9.13) is now published with its original four update assets: the Windows package, checksums, update manifest, and detached signature. Live Signal account linking still requires a manual check with `signal-cli` installed and a Signal phone account available.

## v0.9.14 release draft verification

[Release workflow 50921354535](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50921354535) completed successfully for tag `v0.9.14` at commit `4988673`. The Windows build passed all 71 native tests, and Inno Setup compiled the per-user installer.

The installed-app updater test passed all 24 checks. It silently installed Setup.exe into an isolated per-user directory, accepted and hash-verified a signed update, rejected tampered or invalid-signature cases, applied the package, relaunched ODRYSS, and confirmed the health marker.

The unpublished [ODRYSS v0.9.14 draft](https://github.com/ayoItzzseb/odryss-browser/releases/tag/untagged-5dfe47621cdf09a0a169) contains five assets: Setup.exe, the updater ZIP, checksums, the manifest, and its detached signature. `checksums.txt` includes SHA-256 entries for both downloads. The published v0.9.13 release remains unchanged.

Audit snapshot: repository commit `8197668` (`v0.9.11`), checked on 2026-12-21. Telegram and Signal are not implemented in this version; see [MESSAGING_INTEGRATION.md](MESSAGING_INTEGRATION.md) for the proposed design and feature-specific test gates.

## Checks completed for this audit

| Check | Result |
| --- | --- |
| UI regression suite (rerun after release-preparation edits) | `cd tests/ui && npm ci && npm test` — 10 passed, 0 failed. jsdom printed its expected “navigation not implemented” warning during a simulated link click; the test completed successfully. |
| TypeScript type check (rerun after release-preparation edits) | `npx --yes --package typescript@5.9.3 tsc --noEmit -p tsconfig.json` — exit code 0. |
| GitHub Actions Windows build on the audited commit | [Build run 50585657785](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50585657785) — completed successfully; native unit tests reported 67 passed, 0 failed; portable package completed. |
| GitHub Actions release pipeline for `v0.9.11` | [Release run 50586185408](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50586185408) — build, 67 unit tests, package, signed manifest, and draft-release creation all succeeded. The draft has the Windows zip, checksum, manifest, and detached signature. |

## v0.9.12 release draft verification

[Final workflow run 50854271788](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50854271788) completed successfully. Its Windows build and package steps passed, and the native suite reported 67 passed, 0 failed. The workflow refreshed the unpublished `v0.9.12` draft using source commit `27a5918`; the tag points to `b6eedc9`. The later source changes are limited to release-note encoding and workflow handling.

The draft contains all four required assets. The downloaded zip's `version.txt` is `0.9.12`. Its SHA-256 matches both the manifest and `checksums.txt`. The manifest parses as UTF-8, preserves the em dash in its release notes, and its detached Ed25519 signature verifies against the pinned repository public key. GitHub still reports the release as a draft; it has not been published.

The sandbox did not contain the fetched CEF and SQLite dependencies or a Windows toolchain. The native Windows build, C++ test binary, package scripts, updater/crash end-to-end scripts, and Windows GUI checklist were therefore not rerun locally.

## Remaining checks before publishing v0.9.12

- Run `scripts\test-updater.ps1` and `scripts\test-crash.ps1` on the Windows release build. Retain their full output and confirm the expected checks pass.
- Complete [MANUAL_TESTS.md](../tests/manual/MANUAL_TESTS.md), especially startup, permissions, private-window storage, downloads, updater, and clean shutdown.
- If Linux support is in scope for this release, build and run the CEF app on a supported Linux desktop; that path was not exercised here.
- Review the draft in GitHub and publish it manually only after those checks. The release remains a draft until a maintainer chooses **Publish**.
- Do not advertise Telegram or Signal as shipped until the implementation passes the applicable checks in [MESSAGING_INTEGRATION.md](MESSAGING_INTEGRATION.md).

## GitHub release state at the initial audit

At the initial audit, GitHub had a published `v0.9.11` release with no assets and a separate `ODRYSS v0.9.11` draft containing all four signed assets. The release workflow itself succeeded. The documented release pipeline creates a draft; it does not publish it. The release tag should be incremented for a new draft rather than reusing `v0.9.11`.
