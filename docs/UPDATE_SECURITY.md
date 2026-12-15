# Update Security

The updater is a security-critical component: it downloads executable code
and replaces the running browser. This document states exactly what protects
it, what does **not** protect it, and what remains an accepted limitation.

## Threat model

| Threat | Defence |
| --- | --- |
| Attacker tricks the client into downloading from a hostile server | URL allow-list + HTTPS-only + pinning to the configured repository (see below) |
| TLS interception (malicious CA, corporate MITM) | WinHTTP/Schannel default certificate validation — there is **no** code path in this project that disables certificate checks; a failed TLS handshake is reported as an error |
| Tampered download (bit-flip, corrupted CDN copy) | SHA-256 computed while streaming, must match the manifest **and** `checksums.txt`; mismatch deletes the file |
| Malicious or confused manifest (points at another URL) | Manifest asset URL must be byte-identical to the release asset selected from the GitHub feed; every field strictly validated |
| Malicious zip entries (zip-slip, absolute paths, drive paths, alternate streams) | `apply_update.ps1` validates every entry name before extraction and re-checks resolved destinations; extraction also enforces per-entry and total size caps |
| Path traversal via the task file | The applier re-resolves and validates paths; the package must live inside the update directory; the package hash is re-verified |
| Update crashes at startup | Health check: the new build must confirm startup (`health-ok`); otherwise automatic rollback restores the previous version |
| Metadata tells the browser to run commands | The updater executes nothing from metadata — no command lines, no scripts, no "update hooks". The only executed artifacts are files inside the hash-verified package |
| Secrets in the client | There are none: no tokens, no credentials, no signing keys are embedded; the GitHub API is used anonymously (public data only) |
| Unattended downgrade/malicious re-publish | Only versions *newer* than the installed one are offered (semver strict); drafts and prereleases never reach the stable channel |

## URL allow-list (code: `src/update/url_guard.cpp`)

A download URL is accepted only if all of these hold:

- scheme `https:`, no userinfo (`user:pass@`), port empty or 443;
- host is exactly `github.com`, `objects.githubusercontent.com` or
  `release-assets.githubusercontent.com`;
- on `github.com`, the path must start with
  `/<owner>/<repo>/releases/download/` for the **configured** repository;
- URL length ≤ 2048, no control characters.

Release *metadata* is fetched from exactly one endpoint:
`https://api.github.com/repos/<owner>/<repo>/releases` — built from
`update_config.h`, not from anything in the metadata itself. A metadata
field can never redirect the updater to another host.

## Verification chain, end to end

```
GitHub API (https, api.github.com, anonymous)
  → release feed parsed; asset URLs must pass the allow-list
  → manifest downloaded (release asset); every field validated
  → manifest.installerUrl must equal the selected release asset URL
  → package streamed (https), SHA-256 computed incrementally
  → hash == manifest.installerSha256
  → hash == matching line of checksums.txt
  → package re-hashed from disk at install time
  → zip entries validated; staged layout validated
  → external applier swaps files; health check; rollback on failure
```

Every arrow is a hard failure with a user-readable reason if it does not
hold. Nothing is installed before the full chain passes.

## What a checksum does and does not prove

A SHA-256 match proves the download is **exactly the bytes that the release
process published** — protection against corruption and against
metadata/download-channel confusion.

It does **not** prove who authored those bytes. Anyone who can publish a
release to the repository (i.e., you, or an attacker who has compromised
your GitHub account) can publish both a package and a matching manifest.
That is the trust root: **your GitHub account and repository**.

### Accepted limitations (stated honestly)

1. **No Authenticode code signing yet.** Packages are not signed with a
   certificate; there is no signature verification of the installer binary.
   Mitigations in place: the trust root is the GitHub repository over
   pinned URLs with hash verification, and nothing is executed outside the
   package contents. If your GitHub account is compromised, updates from it
   would be trusted by all clients.
2. **No signed/encrypted update manifests.** The manifest is authenticated
   transitively: it is an asset *of a release in the trusted repository*
   fetched over validated TLS. A stronger design (minisign/ed25519 signatures
   produced by a key held offline, public key compiled into the client) is
   the recommended next step; it is intentionally not implemented here
   because a homemade key file without proper ceremony adds no real security
   over the current model.
3. **Anonymous API use means rate limits.** Deliberate: embedding a token
   would put a credential in every copy of the browser.

### How to add Authenticode signing later

1. Acquire an code-signing certificate (OV or EV) from a CA.
2. In `release.yml`, after packaging: `signtool sign /fd SHA256 /tr
   <timestamp-url> /td SHA256 dist\package\odryss.dll dist\package\odryss.exe`
   (store the PFX as an Actions secret, `azure/trusted-signing` is an
   alternative).
3. Re-zip, then generate the manifest as usual — signatures are inside the
   hashed package.
4. Optional client-side hardening: verify the Authenticode signature of
   `odryss.dll` in the staged package before allowing install (WinVerifyTrust).

## Operational invariants

- Never set `ODRYSS_UPDATE_REPO` to a repository you do not control.
- Never disable certificate validation "to make a test work".
- Never mark a package `mandatory: true` unless you are prepared to block
  older clients (the field exists; the current client surfaces it in the UI
  but does not force-install).
- The applier refuses to run if the browser process is still alive after
  60 s — it never kills the browser to force an update.

## Reporting a problem

Send `<user_dir>/update/apply-update.log` and `last-error.txt` (they contain
paths, hashes and step-by-step applier output — no browsing data, no URLs
beyond the update infrastructure).
