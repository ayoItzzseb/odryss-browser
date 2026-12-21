# Test results and release checks

Audit snapshot: repository commit `8197668` (`v0.9.11`), checked on 2026-12-21. Telegram and Signal are not implemented in this version; see [MESSAGING_INTEGRATION.md](MESSAGING_INTEGRATION.md) for the proposed design and feature-specific test gates.

## Checks completed for this audit

| Check | Result |
| --- | --- |
| UI regression suite (rerun after release-preparation edits) | `cd tests/ui && npm ci && npm test` — 10 passed, 0 failed. jsdom printed its expected “navigation not implemented” warning during a simulated link click; the test completed successfully. |
| TypeScript type check (rerun after release-preparation edits) | `npx --yes --package typescript@5.9.3 tsc --noEmit -p tsconfig.json` — exit code 0. |
| GitHub Actions Windows build on the audited commit | [Build run 50585657785](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50585657785) — completed successfully; native unit tests reported 67 passed, 0 failed; portable package completed. |
| GitHub Actions release pipeline for `v0.9.11` | [Release run 50586185408](https://github.com/ayoItzzseb/odryss-browser/actions/runs/50586185408) — build, 67 unit tests, package, signed manifest, and draft-release creation all succeeded. The draft has the Windows zip, checksum, manifest, and detached signature. |

The sandbox did not contain the fetched CEF and SQLite dependencies or a Windows toolchain. The native Windows build, C++ test binary, package scripts, updater/crash end-to-end scripts, and Windows GUI checklist were therefore not rerun locally.

## Checks required before publishing a new release

- Run `scripts\bootstrap.ps1`, `scripts\build.ps1 -Config Release`, and `build\Release\odryss_tests.exe` on a clean Windows machine. Confirm 67/67 tests pass.
- Run `scripts\test-updater.ps1` and `scripts\test-crash.ps1` on the Windows release build. Retain their full output and confirm the expected checks pass.
- Complete [MANUAL_TESTS.md](../tests/manual/MANUAL_TESTS.md), especially startup, permissions, private-window storage, downloads, updater, and clean shutdown.
- Confirm the generated release draft is for the intended tag and includes `odryss-windows-x64-<tag>.zip`, `checksums.txt`, `update-manifest.json`, and `update-manifest.json.sig`.
- Verify the signature against the pinned public key, confirm the manifest's package hash matches the zip, and inspect the zip's version before publishing. Publishing remains a human review step.
- Do not advertise Telegram or Signal as shipped until the implementation passes the applicable checks in [MESSAGING_INTEGRATION.md](MESSAGING_INTEGRATION.md).

## GitHub release state at the initial audit

At the initial audit, GitHub had a published `v0.9.11` release with no assets and a separate `ODRYSS v0.9.11` draft containing all four signed assets. The release workflow itself succeeded. The documented release pipeline creates a draft; it does not publish it. The release tag should be incremented for a new draft rather than reusing `v0.9.11`.
