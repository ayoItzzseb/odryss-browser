# Contributing to ODRYSS

Thank you for looking at ODRYSS. This is currently a solo development
project; the rules below keep the codebase consistent and auditable.

## Ground rules

1. **Security first.** Never disable the CEF sandbox, certificate validation,
   or process isolation for convenience. New code that touches privilege
   boundaries (bridge, request handling, file access) must state its trust
   assumptions in a comment and in `docs/SECURITY.md`.
2. **No secrets, ever.** Do not commit API keys, tokens, credentials, or
   personal data. Do not rely on CI to detect secrets; inspect changes before
   pushing.
3. **Real implementations only.** No mock buttons, no fake statistics, no
   placeholder settings. If a feature cannot be finished, document the gap
   in `docs/LIMITATIONS.md` instead of shipping a stub that pretends.
4. **Measure before optimizing.** Performance claims need numbers from
   `scripts/benchmark.ps1`.

## Build and test before proposing changes

```powershell
scripts\build.ps1 -Config Release
.\build\Release\odryss_tests.exe   # must complete with zero failures
```

Unit tests live in `tests/unit` and are deliberately CEF-free (pure logic:
JSON, omnibox classification, filter parsing, bookmarks, settings). New
pure-logic features must ship with tests. Windows-specific paths are covered
by `tests/manual/MANUAL_TESTS.md`.

## Code style

- C++17, 4-space indent, `#pragma once` guards, `odr::` namespace.
- One responsibility per file; no giant sources.
- Comments explain *why*, not *what*.
- TypeScript: strict mode (`tsconfig.json`), no new runtime dependencies
  without discussion.

## Commit messages

Present-tense, imperative, scoped:

```
privacy: fix allowlist persistence for stripped hosts
```

## Reporting security issues

See [SECURITY.md](SECURITY.md). Do not open a public issue for a suspected
vulnerability; contact the repository owner through GitHub as described there.

## License

By contributing you agree that your contributions are licensed under the
project's BSD 3-Clause license (see LICENSE).
