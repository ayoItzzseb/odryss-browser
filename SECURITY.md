# Security policy

ODRYSS is a browser: it renders untrusted web content and must treat every
byte outside its own origin as hostile. The full engineering security notes
live in [docs/SECURITY.md](docs/SECURITY.md) — process sandbox, privilege
boundaries, permission handling, private-window isolation, and logging
privacy are all documented there.

## Supported versions

| Version | Status |
| --- | --- |
| 0.9.x (main branch) | Active development — security fixes land here |
| Earlier tags | Not supported |

## Reporting a vulnerability

This is a private development repository. If you find a vulnerability:

1. Do **not** open a public issue.
2. Describe the component (file + function), the precondition, and the
   impact. Include a minimal reproduction.
3. Contact the repository owner directly (GitHub contact) — allow up to
   7 days for an initial response.

Accepted reports receive a fix or a documented mitigation; credit is given
on request.

## Non-negotiables for any change

- CEF sandbox stays enabled (`settings.no_sandbox = false` is hardcoded).
- Certificate errors are never bypassed (`OnCertificateError` denies).
- The UI bridge rejects non-internal origins (see `bridge_router.cpp`).
- Downloads are never executed automatically.
- Filter lists are parsed as data — never executed.
- No telemetry, no outbound requests beyond user navigation, the
  configurable search suggestions, and favicon fetches for visited sites.

## Security-relevant configuration

- `.github/dependabot.yml` — automated dependency version updates.
- `.github/workflows/codeql.yml` — manual-trigger CodeQL scan (requires
  GitHub Advanced Security on private repositories; documented in
  docs/BUILD.md).
- `.github/workflows/build.yml` — build + unit tests on Windows runners.
