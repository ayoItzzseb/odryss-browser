# Releasing ODRYSS

This is the complete, repeatable process for shipping a new ODRYSS version
through the automatic update system. One-time setup first, then a 3-step
loop you can repeat for every release.

## One-time setup

1. **Publish the repository** (skip if already done):
   ```
   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\push-to-github.ps1
   ```
   This publishes the source tree to `https://github.com/ayoItzzseb/odryss-browser`
   (git will ask you to log in with the browser the first time).

2. **Verify the update source is correct.** The repository that installations
   check for updates is defined in exactly one place:
   `src/update/update_config.h` (`repo_owner` / `repo_name`). It must match
   the repository you publish releases to. An override for testing exists:
   set the environment variable `ODRYSS_UPDATE_REPO=owner/name`.

3. **Enable GitHub Actions.** Ensure Actions are enabled and the repository's
   policy allows the checkout, cache, setup-node, and release tools used by
   `.github/workflows/release.yml`. The workflow declares `contents: write`
   for draft creation; do not enable unrelated actions just to make this
   workflow run.

4. **Add the update signing key as a repository secret.** Releases are
   rejected by every ODRYSS build unless `update-manifest.json` carries a
   valid **Ed25519** signature from the pinned key in
   `src/update/update_key.cpp`. The workflow reads the private key from the
   secret `ODRYSS_SIGNING_KEY` (base64 of the key file) and fails if it is
   missing.

   ```
   # base64 of the key file, one line:
   [Convert]::ToBase64String([IO.File]::ReadAllBytes("C:\path\to\odryss-update-signing.key")) > "$env:TEMP\odryss-key.b64"
   gh secret set ODRYSS_SIGNING_KEY --repo ayoItzzseb/odryss-browser < "$env:TEMP\odryss-key.b64"
   Remove-Item "$env:TEMP\odryss-key.b64"
   ```

   Verify the public half matches the pinned key before you ship anything:

   ```
   build\tools\Release\odryss_sign.exe verify <public.key> update-manifest.json update-manifest.json.sig
   ```

   The pinned public key is in `src/update/update_key.cpp`
   (`decb2a62e5beaf6200328d35fcb08a6ec4d89615f7b2c535e12b64b7bea0f57d`).
   If you need a new key pair: `build\tools\Release\odryss_sign.exe keygen
   secret.key public.key` — or generate it with OpenSSL Ed25519 — and see
   "Key rotation" in [UPDATE_SECURITY.md](UPDATE_SECURITY.md) before changing
   the pinned key. **Never commit `*.key` / `*.pem`** (`.gitignore` blocks
   them) and never store the secret in a release asset.

## Publishing a release (the repeatable part)

### 1. Update the version and notes

| File | Value |
| --- | --- |
| `CMakeLists.txt` | `set(ODRYSS_VERSION "X.Y.Z" ...)` |
| `resources/win/odryss.rc` | `VER_FILEVERSION X,Y,Z,0` + the two `*_STR` strings |
| `docs/RELEASE-NOTES.md` | add the version's notes (they become the release notes) |

The release workflow passes the tag version to the build and package scripts,
so beta tags embed the same prerelease version as the package. The installer
receives a separate numeric four-part Windows file version. Commit your changes.

### 2. Tag and push the tag

```
git tag vX.Y.Z
git push origin vX.Y.Z
```

The tag pattern is strict: `vMAJOR.MINOR.PATCH` for **stable**,
`vMAJOR.MINOR.PATCH-beta.N` for **beta**. Anything else is rejected by the
workflow. Pushing an ordinary commit (no tag) never creates a release.

### 3. Review and publish the draft

The workflow builds ODRYSS on a clean Windows runner, runs the UI and native
unit tests, verifies that the signing secret matches the public key pinned in
the client, installs the per-user Inno Setup installer in isolation, and runs
the updater E2E checks (including checksum rejection). It then packages the
portable build, compiles the installer, computes checksums, signs the update
manifest, and creates a **draft release** with
five assets:

```
ODRYSS-Setup-X.Y.Z.exe             first-time Windows installer
odryss-windows-x64-vX.Y.Z.zip     canonical built-in updater package
checksums.txt                     SHA-256 of the installer and update ZIP
update-manifest.json              what the updater reads
update-manifest.json.sig          Ed25519 signature over the manifest (pinned key)
```

The installer defaults to `%LOCALAPPDATA%\Programs\ODRYSS`, so it can update
its own files without administrator access. The portable ZIP remains the
updater payload. The installer is not Authenticode-signed; Windows may show a
publisher or SmartScreen warning when it is first downloaded.

If the signing secret is missing the run fails before creating the release —
an unsigned release would be ignored by every ODRYSS client.

Watch the run under the *Actions* tab (the first run downloads CEF ~173 MB;
later runs reuse the cache). When it finishes, open the *Releases* page:

- **Edit the draft** if you want nicer release notes (this is your explicit
  approval step);
- press **Publish release**.

Only a *published* release appears in `api.github.com/.../releases`, so only
publishing ships the update to running installations. Existing ODRYSS
browsers pick it up within ~6 hours (or instantly via *Check for updates*),
show the update pill, download, verify, and install after the user clicks
*Restart and update*.

### Beta channel

Tag `v1.1.0-beta.1` → the workflow marks the release as a prerelease with
channel `beta`. Stable-channel installations ignore it; users who switch to
Settings → Updates → channel *Beta* get it. To move a beta to stable, tag
the same code as a final version (e.g. `v1.1.0`).

### Release checklist

- [ ] version bumped in `CMakeLists.txt`, `resources/win/odryss.rc` and
      `docs/RELEASE-NOTES.md`
- [ ] UI regression tests and `odryss_tests.exe` pass in CI
- [ ] release workflow's `scripts\test-updater.ps1 -InstallerPath <Setup.exe>`
      passes, including update, relaunch, and health check
- [ ] optionally: `scripts\test-crash.ps1` passes
- [ ] Release workflow confirms `ODRYSS_SIGNING_KEY` matches the pinned key
- [ ] tag pushed → draft has all five assets, including the installer and
      `update-manifest.json.sig`
- [ ] draft reviewed, then **Publish release**
- [ ] test the real updater from the previous version: *Check for updates* →
      update pill → *Restart and update* (or run the new release's Setup.exe
      once and let the next release update it)

## Rolling back a bad release

There is no un-publish button that matters — clients may have already seen
the version. The safe procedure:

1. **Fix forward:** tag a new version `vX.Y.Z+1` with the fix; users who
   already updated get it through the normal flow.
2. If the bad release is still a **draft**: just delete it.
3. If clients are stuck: the updater only ever offers versions *newer* than
   the installed one, so a re-published older tag cannot pull anyone back —
   always fix forward. Failed installs self-rolled-back
   (see `docs/AUTO_UPDATER.md` → Troubleshooting).
4. Rotating the update source (rare): change `src/update/update_config.h`,
   ship it in a release; then tag releases on the new repository. Do not
   delete old releases that users may be mid-download from.

## Windows installer and update package

The optional Inno Setup installer is for first-time Windows installations. It
wraps the same `dist\package` directory and installs per-user under
`%LOCALAPPDATA%\Programs\ODRYSS`. The built-in updater continues to download
and apply `odryss-windows-x64-<tag>.zip`; it does not run the Setup.exe. Keep
the ZIP as the canonical update payload.

## Secrets

One repository secret is required: **`ODRYSS_SIGNING_KEY`** — base64 of the
Ed25519 secret key file (see one-time setup step 4). It is only exposed to the
`release.yml` workflow for the manifest-signing step, is written to a
temporary file for the duration of that step, and is deleted immediately
afterwards. It is never placed in the package or the client.

Release creation uses the temporary `GITHUB_TOKEN` granted to the job. The
updater in the browser never authenticates to GitHub at all (public API only),
so there is nothing to leak from client builds. The public key in
`src/update/update_key.cpp` is not a secret.

### If the signing key leaks

1. Generate a new key pair and prepare a transition release as described in
   "Key rotation" in [UPDATE_SECURITY.md](UPDATE_SECURITY.md).
2. Replace `ODRYSS_SIGNING_KEY` with the new key once the transition release
   is published.
3. Delete any draft/asset that the leaked key signed.

A leaked key does **not** let an attacker push a release without repository
write access, but combined with a compromised GitHub account it defeats the
signature check — rotate promptly.
