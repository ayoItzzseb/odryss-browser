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
| Tampered or forged manifest (points at another URL or package hash) | **Ed25519 signature** over the exact manifest bytes, checked against a public key compiled into the client **before** the manifest is parsed; a release without the `.sig` asset is ignored |
| Compromised GitHub account / someone with repository push access | They can publish a release, but without the signing private key they cannot produce a manifest this client accepts; the client stays on its installed version |
| Malicious zip entries (zip-slip, absolute paths, drive paths, alternate streams) | `apply_update.ps1` validates every entry name before extraction and re-checks resolved destinations; extraction also enforces per-entry and total size caps |
| Path traversal via the task file | The applier re-resolves and validates paths; the package must live inside the update directory; the package hash is re-verified |
| Update crashes at startup | Health check: the new build must confirm startup (`health-ok`); otherwise automatic rollback restores the previous version |
| Metadata tells the browser to run commands | The updater executes nothing from metadata — no command lines, no scripts, no "update hooks". The only executed artifacts are files inside the signed-manifest, hash-verified package |
| Secrets in the client | There are none: no tokens, no credentials, no **private** signing keys are embedded; the GitHub API is used anonymously (public data only). The Ed25519 *public* key is compiled in, which is not a secret |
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

**Test-mode exception:** when `ODRYSS_UPDATE_TEST=1` is set, the API base may
be a loopback HTTP URL (`http://127.0.0.1:<port>` or `http://localhost:<port>`)
and asset URLs under that same loopback base are accepted so
`scripts/test-updater.ps1` can exercise the pipeline offline. TLS is never
disabled, and outside test mode the rules above are absolute.

## Signed manifests (Ed25519)

SHA-256 proves the download matches the manifest; the signature proves **who
wrote the manifest**. The trust root is a 32-byte Ed25519 public key compiled
into the binary (`src/update/update_key.cpp`):

```
decb2a62e5beaf6200328d35fcb08a6ec4d89615f7b2c535e12b64b7bea0f57d
```

- **Signing** happens only in the release workflow (`.github/workflows/release.yml`)
  or locally with `scripts/make_update_manifest.ps1 -SignKeyFile <key>`. CI
  reads the key from the repository secret `ODRYSS_SIGNING_KEY`, writes it to a
  temporary file, signs, and deletes the file. The private key is never in the
  repository, in a package, or in a client build.
- **Verification** (`UpdateService::CheckNow`): the detached signature asset
  `update-manifest.json.sig` is fetched, decoded (must be exactly 64 bytes),
  and verified over the **exact bytes** of `update-manifest.json` with the
  pinned key. Only after this succeeds is the manifest text handed to the
  parser. A missing asset, a failed download, a malformed signature or a
  mismatched key all reject the release — there is no "unsigned allowed" or
  "verification failed, continue anyway" path.
- **Crypto library:** public-domain TweetNaCl (`third_party/tweetnacl`,
  provenance and local edits in its `README.md`) wrapped by
  `src/update/ed25519.*`. No OpenSSL or other runtime dependency. Keys use the
  standard RFC 8032 encoding and were cross-checked against OpenSSL (the
  pinned key above was generated with OpenSSL and derives identically in
  `odryss_sign`).
- **Key files:** plain text. Secret file: 128 hex chars = 32-byte seed +
  32-byte public key; public file: 64 hex chars. Signature asset: text with
  optional `#` comments and one base64 line.
- **Release selection is fail-closed:** `release_selector` requires all four
  assets (`odryss-windows-x64-<tag>.zip`, `update-manifest.json`,
  `update-manifest.json.sig`, `checksums.txt`) and an allow-listed URL for
  each. A release without the signature asset is not even considered.

What the signature does **not** protect against:

- **A leaked signing key.** Whoever holds the private key can sign a manifest
  the client accepts. Keep it offline, in a password manager / hardware-backed
  store, and set it as a GitHub secret only for CI. If it leaks: generate a
  new key pair, change the pinned key in `src/update/update_key.cpp`, and ship
  a new release (see "Key rotation" below). Users on an older build remain
  vulnerable to the leaked key until they update.
- **A malicious build of the browser itself.** A client binary is only as
  trustworthy as how you obtained it; the signature protects the update
  channel after a trusted build is installed, not the initial download.

### Key rotation

The client pins exactly **one** key, so rotation takes two releases:

1. Generate a new pair: `odryss_sign keygen new.key new.pub` (or OpenSSL).
2. **Transition release** (signed with the *old* key, because installed
   clients only trust that key): replace `kPublicKeyHex` in
   `src/update/update_key.cpp` with the new public key, update any tests that
   reference the pinned key, bump the version, and push its tag while the
   `ODRYSS_SIGNING_KEY` secret still holds the old key.
3. Once that release is out (and ideally widely installed), switch the
   `ODRYSS_SIGNING_KEY` secret to the new key and revoke/retire the old one.
   Later releases signed with the new key are accepted by the transition
   build; clients that never installed the transition build would stop
   receiving updates, which is the intended failure mode for a retired key.

There is no multi-key grace period in the client today; add a list of pinned
keys if you need old and new keys accepted simultaneously.

## Verification chain, end to end

```
GitHub API (https, api.github.com, anonymous)
  → release feed parsed; four asset URLs must pass the allow-list
  → manifest + update-manifest.json.sig downloaded (release assets)
  → Ed25519 signature verifies over the exact manifest bytes (pinned key)
  → manifest parsed; every field validated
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

## Accepted limitations (stated honestly)

1. **No Authenticode code signing yet.** Packages are not signed with a
   Windows Authenticode certificate; Windows SmartScreen may warn about the
   downloaded zip/exe. The update channel itself is authenticated by the
   Ed25519-signed manifest + SHA-256 + TLS; nothing is executed outside the
   package contents. If the GitHub account *and* the signing key are both
   compromised, updates from that attacker would be trusted.
2. **The manifest signature is checked by the browser, not by Windows.** Other
   software on the machine (malware, a local admin) can still modify files on
   disk — that is outside the threat model (the attacker already has code
   execution).
3. **Anonymous API use means rate limits.** Deliberate: embedding a token
   would put a credential in every copy of the browser.
4. **Test hooks exist in release builds.** `ODRYSS_UPDATE_TEST` +
   `ODRYSS_UPDATE_API_BASE`/`ODRYSS_UPDATE_PUBKEY` are honored at runtime to
   allow the offline end-to-end test. They have to be set explicitly in the
   process environment; a normal launch never sets them, and they can only
   relax the API host to loopback while pinning whatever key the user passed.
   If you want them compiled out of release builds, guard them with a
   compile-time flag — that is not done today.

### How to add Authenticode signing later

1. Acquire a code-signing certificate (OV or EV) from a CA.
2. In `release.yml`, after packaging: `signtool sign /fd SHA256 /tr
   <timestamp-url> /td SHA256 dist\package\odryss.dll dist\package\odryss.exe`
   (store the PFX as an Actions secret, `azure/trusted-signing` is an
   alternative).
3. Re-zip, then generate and sign the manifest as usual — Authenticode
   signatures are inside the hashed package.
4. Optional client-side hardening: verify the Authenticode signature of
   `odryss.dll` in the staged package before allowing install (WinVerifyTrust).

## Operational invariants

- Never commit a signing key, `.pem`, or `.key` file. `.gitignore` excludes
  them; the private key lives outside the repository.
- Never set `ODRYSS_UPDATE_REPO` to a repository you do not control.
- Never disable certificate validation "to make a test work".
- Never ship a release whose manifest is not signed by the pinned key — the
  release workflow fails rather than produce an unsigned manifest.
- Never mark a package `mandatory: true` unless you are prepared to block
  older clients (the field exists; the current client surfaces it in the UI
  but does not force-install).
- The applier refuses to run if the browser process is still alive after
  60 s — it never kills the browser to force an update.

## Reporting a problem

Send `<user_dir>/update/apply-update.log` and `last-error.txt` (they contain
paths, hashes and step-by-step applier output — no browsing data, no URLs
beyond the update infrastructure).
