# ODRYSS security notes

## Process sandbox

- **Windows**: the CEF sandbox is compiled in and enabled (bootstrap model:
  `odryss.exe` is CEF's `bootstrap.exe`, which creates the sandbox info
  object and passes it to `RunWinMain`; the handle is forwarded to
  `CefExecuteProcess` and `CefInitialize`; `settings.no_sandbox = false` is
  hardcoded; a missing sandbox handle aborts with an explicit error).
  Renderer processes run inside the Chromium sandbox with no file/network
  system access.
- **Linux**: the CEF binary distribution does not ship the setuid
  `chrome-sandbox` helper configured for arbitrary users; ODRYSS runs
  unsandboxed there. This is a documented platform limitation, not a choice;
  the code keeps the same structure so a properly installed helper would be
  used automatically.

## Certificate and TLS policy

`OnCertificateError` **never bypasses** a certificate error: the callback
always denies and Chromium renders its interstitial. There is no UI or
setting to override certificate errors.

## Privilege boundaries

1. **Bridge origin checks** (`BridgeHandler::OnQuery`): only the chrome UI
   browser or the MAIN frame of an internal page may call bridge methods.
   Arbitrary web content cannot invoke privileged operations (tab control,
   file deletion, settings, extension import).
2. **Internal pages are not embeddable**: every served response sets
   `X-Frame-Options: DENY` and `frame-ancestors 'none'`; the HTTP server
   binds 127.0.0.1 only with an ephemeral port, so remote pages cannot reach
   it, and the `CSP` restricts script/style/image/connect sources.
3. **Downloads are never executed automatically.** `OnBeforeDownload` chooses
   a sanitized file name, never overwrites (unique-name logic or the native
   Save-As dialog), and the download page only offers "open containing
   folder".
4. **Pop-ups require a user gesture**; `OnBeforePopup` blocks gesture-less
   pop-ups and routes allowed ones into tabs.
5. **Filter lists are data, never code**: the parser treats every line as a
   matching rule; no evaluation, no `eval`, no code generation.
6. **Path safety**: the UI server and scheme handler resolve only
   whitelisted page directories, reject `..` traversal, and verify the final
   path stays under the page root. The favicons handler serves single file
   names with sanitized characters only.

## Permissions

Camera/microphone/desktop capture (`OnRequestMediaAccessPermission`) and
generic prompts (`OnShowPermissionPrompt`) are surfaced through the UI with
remember allow/deny per origin stored in SQLite (`permissions` table).
Deny-by-default for unremembered origins; remembered decisions win over
prompts. Clearing browsing data also resets permissions.

## Private windows

Private windows use a dedicated `CefRequestContext` with an **empty cache
path** — all storage is memory-only: no disk cache, no persisted cookies, no
history recording, no session rows, no extension loading (extensions attach
to the global context only). Closing the last private window drops the
context.

## Logging privacy

The ODRYSS log file (`logs/odryss.log`) records lifecycle events, counters,
and errors **without URLs, page titles, or user paths**. Callers must pass
non-sensitive text (enforced by convention and noted at every call site;
file paths in errors are stripped to basenames). The separate CEF log
(`logs/cef.log`, WARN level) contains Chromium-internal messages and is
rotated implicitly by CEF.

## Data collection

None. ODRYSS has no telemetry, no crash reporting, no update pings, and no
analytics. The only outbound requests besides user navigation are:
search-suggestion fetches to the selected engine (disableable), favicon
downloads for sites the user visits, and filter-list updates performed
through the build script (in-app list updates are roadmap; the browser
itself never fetches lists on its own at runtime in this version).

## Updater

None bundled. Updates are manual (replace the package). This avoids an
attack channel until a signed updater is designed.
