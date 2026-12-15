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

3. **Enable GitHub Actions.** In the repository: Settings → Actions →
   General → *Allow all actions* (the workflow needs `contents: write`,
   which it declares itself — nothing else to configure). The workflow file
   is `.github/workflows/release.yml`.

## Publishing a release (the repeatable part)

### 1. Update the version in three places

| File | Value |
| --- | --- |
| `CMakeLists.txt` | `set(ODRYSS_VERSION "X.Y.Z" ...)` |
| `resources/win/odryss.rc` | `VER_FILEVERSION X,Y,Z,0` + the two `*_STR` strings |
| `docs/RELEASE-NOTES.md` | add the version's notes (they become the release notes) |

Commit your changes.

### 2. Tag and push the tag

```
git tag vX.Y.Z
git push origin vX.Y.Z
```

The tag pattern is strict: `vMAJOR.MINOR.PATCH` for **stable**,
`vMAJOR.MINOR.PATCH-beta.N` for **beta**. Anything else is rejected by the
workflow. Pushing an ordinary commit (no tag) never creates a release.

### 3. Review and publish the draft

The workflow now builds ODRYSS on a clean Windows runner, runs the unit
tests, packages the portable build, computes checksums and creates a
**draft release** with three assets:

```
odryss-windows-x64-vX.Y.Z.zip     the update package
checksums.txt                     SHA-256 of that exact zip
update-manifest.json              what the updater reads
```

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

### First release after this document

Your first real release will be **v0.9.5** (this codebase). Pushing that tag
produces the draft; publishing it gives every existing 0.9.x installation a
working in-browser update path for all future versions.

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

## Why there is no installer.exe asset

The update system ships the portable package: it swaps application files in
place and leaves no registry footprint to migrate. An installer would be a
second, harder-to-test packaging path with no benefit for updates. If you
want one later, add an Inno Setup job to `release.yml` that wraps the same
`dist\package` directory — but keep `odryss-windows-x64-<tag>.zip` as the
canonical update payload.

## Secrets

The workflow requires **no repository secrets**. Release creation uses the
temporary `GITHUB_TOKEN` granted to the job. The updater in the browser
never authenticates to GitHub at all (public API only), so there is nothing
to leak from client builds.
