# Repaired features (v0.9.8 repair pass)

* **Omnibox suggestions**: the popup now loads the bridge, so clicking a suggestion navigates and the first-render replay (`chrome.suggestReady`) reaches native code.
* **Failed navigations**: the error page is centred and styled; Try again unchanged.
* **Extensions page**: styled rows, version/MV metadata, error box, action buttons.
* **Bookmarks**: Export JSON writes real, indented JSON that imports back to the same tree. Only bookmark rows that open something look and behave clickable (pointer cursor, Tab/Enter).
* **Start page, bookmarks, history, downloads, extensions, settings, tabs, suggestions**: website-controlled strings are shown as text only.
* **Privacy indicator**: a shield button next to the star shows the blocked count (1.2k / 99k+ for large numbers) and opens Settings. Downloads is only Downloads again.
* **Tabs**: the correct active tab at startup; globe fallback icon with no extra request.
* **Context menu**: a native menu at the cursor (link, image, selection, edit, back/forward/reload, view source, inspect), dismissed by the OS on outside click or Escape.
* **Main menu**: anchored to the menu button's right edge and clamped (but see L1 in `AUDIT_REPAIR_REPORT.md`).
* **History**: clearing resets the search field.
* **Toolbar**: min-width buttons, own sizing for the update pill, shrinking omnibox.
* **Security**: `tabs.create` only accepts allow-listed URL schemes.
