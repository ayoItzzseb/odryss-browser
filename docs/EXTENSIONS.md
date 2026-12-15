# ODRYSS extension support — honest capability matrix

## Background

CEF removed its C-level extension management API
(`CefExtension`/`CefExtensionHandler`/`CefRequestContext::LoadExtension`)
from the source and binary distributions around M126–129 (issue #3685).
Modern CEF (M128+) ships the **Chrome bootstrap** in all binaries, which
supports Chromium's **native** extension loading through the command line.

ODRYSS therefore loads extensions the same way Chromium itself does during
development: `--load-extension=<path1>,<path2>...`, appended by
`OdryssApp::OnBeforeCommandLineProcessing` before `CefInitialize` from the
managed extension registry (`<user_dir>/extensions/<id>/`).

## What works (implemented and code-verified)

| Capability | Status |
| --- | --- |
| Load unpacked MV2/MV3 extensions from folders | Yes (`--load-extension`) |
| Extension manager page (`ui/extensions`) | Yes: list, enable/disable, remove, import from folder path |
| Manifest parsing (name/version/permissions/MV level) | Yes, own JSON parser |
| Persistence of enable/disable state | Yes, SQLite `extensions` table |
| Invalid-manifest error reporting | Yes (shown in the manager page) |
| Content scripts, `chrome.storage`, basic `chrome.runtime` | Follow Chromium's own support inside the bootstrap |

## What is unverified / known gaps (test on Windows, report back)

- **No Chrome Web Store installs.** There is no browser-signin, no CRX
  unpacking, no store integration. Only unpacked folders.
- **Enable/disable takes effect on next launch.** Chromium has no runtime
  unload for `--load-extension` folders; the manager states this explicitly.
- Extension popups, options pages, and `chrome://extensions` rendering inside
  Alloy-style windows depend on the Chrome runtime's dialog support and must
  be verified per-extension on the target machine.
- Some Web APIs that extensions rely on (e.g. `webRequest` blocking paths)
  behave as Chromium ships them; MV2 blocking webRequest is deprecated
  upstream — prefer MV3 test subjects.
- The CEF forum tracks chrome-runtime extension quirks; CEF 158 is a
  recent stable branch, and extension behavior may change between CEF
  versions.

## Testing procedure (Windows build)

1. Build and run ODRYSS.
2. Prepare an unpacked extension, e.g. a minimal MV3 one:

   ```
   manifest.json:
   {
     "manifest_version": 3,
     "name": "ODRYSS Test",
     "version": "1.0",
     "permissions": ["storage"],
     "content_scripts": [{"matches": ["<all_urls>"],
                          "js": ["content.js"]}]
   }
   ```

3. `ui/extensions` page -> paste the folder path -> "Load unpacked".
4. Restart ODRYSS (enable/disable applies at launch).
5. Open `chrome://extensions` in the address bar — verify the extension
   shows as loaded with no errors (this is Chromium's own registry view).
6. Confirm content-script effects on a test page.
7. Record results (extension name, version, result, notes) in the table
   below — this is the deliverable "tested extension compatibility report".

## Verified extensions table (fill in on Windows)

| Extension | MV | Loaded | Content scripts | Popups | Notes |
| --- | --- | --- | --- | --- | --- |
| (to be tested on Windows build) | | | | | |

## Architecture notes

- `ExtensionManager::ScanAndLoad` runs before `CefInitialize` so the command
  line is ready. Invalid manifests are recorded but never crash the browser.
- Import copies the folder tree into the managed directory (the source
  folder may be deleted afterwards without breaking the extension).
- Removal deletes the folder and the registry row.
- The diagnostics page reports the extension count and any manifest errors.
