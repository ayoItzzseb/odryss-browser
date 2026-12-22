# ODRYSS bootstrap test suite

Automated tests for the first-run dependency pipeline (`fetch_cef.ps1`,
`fetch_deps.ps1`, `bootstrap-common.psm1`). A local failure-injection HTTP
server (`_testserver.ps1`, pure .NET sockets) simulates:

- normal downloads with `Accept-Ranges` + `ETag` (`/good/...`),
- servers that ignore Range requests (`/noranges/...`),
- interrupted transfers (`/dropafter/...?bytes=N`, `/flaky/...?failfirst=N`),
- hanging servers (`/hang/...`) for timeout tests,
- ETag changes (`/changedetag/...`) for If-Range tests,
- HTTP 404 / 500 responses.

## Run

Windows (PowerShell 5.1+):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\tests\run-download-tests.ps1
```

Linux / PowerShell 7+:

```bash
pwsh -File scripts/tests/run-download-tests.ps1
```

Useful flags: `-Filter T03` (single test), `-IncludeRealCdn` (adds four
probes against the real cef-builds.spotifycdn.com server; needs internet).

Exit code 0 = all tests passed.

## What is covered

| Test group | Scenario |
| --- | --- |
| T01 | every `.ps1`/`.psm1` parses without syntax errors (catches PS 5.1 incompatible syntax) |
| T02 | happy path download → integrity check → extraction → validation → install; second run reuses the install |
| T03 | interrupted download keeps a `.part` file; retry resumes via validated HTTP Range (206); final size exact |
| T04 | server without Range support: restart from scratch, never append |
| T05 | truncated archive on disk becomes a resume base and completes |
| T06 | corrupt archive rejected by the tar integrity check and quarantined (`.invalid-*`), nothing installed |
| T07 | failing download preserves an existing valid CEF install |
| T08 | structurally invalid distribution (missing libcef.lib) fails validation before install |
| T09 | `-Force` swap: new distribution installed after validation, old backup removed |
| T10 | PE machine detection (x64/x86/unknown) blocks non-x64 distributions |
| T11/T12 | curl-only and Invoke-WebRequest-only paths work |
| T13 | method fallback: Net fails mid-body → curl recovers (with resume) |
| T14 | If-Range/ETag: stale entity → full restart; matching entity → resume |
| T15/T16 | VS product/generator mapping (18 = VS 2026) and error classification |
| T17 | fetch_deps SQLite flow end-to-end via the local server |
| T18 | real CDN probes (HEAD metadata, size, Accept-Ranges, ETag) |

The suite runs entirely offline except `-IncludeRealCdn`. GitHub Actions does
not currently invoke this bootstrap suite; on Windows the same command works
in Windows PowerShell 5.1.

## run-update-tests.ps1 (Windows)

Exercises the release/update tooling with real fixtures inside %TEMP%:

    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\tests\run-update-tests.ps1

Cases: manifest generation, successful install with health handshake,
tampered package (SHA-256 mismatch) refused, zip-slip package refused,
incomplete package refused, and broken new build -> full rollback.
No real ODRYSS installation or user data is touched.
