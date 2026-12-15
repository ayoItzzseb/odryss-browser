# ODRYSS roadmap

## v0.9.0 (this release) — shipped

- Working CEF 158 browser with custom chrome UI + start page
- Multi-tab, omnibox with URL/search classification + suggestions
- Bookmarks (tree, bar, manager, import/export), history, settings
- Real ad/tracker blocking (EasyList + EasyPrivacy), per-site allowlist
- Downloads with pause/resume/cancel/retry and metadata persistence
- Private windows (isolated in-memory request context)
- Tab sleeping with audio/pinned exclusions + session restore
- Extension manager (--load-extension) with honest capability docs
- Diagnostics page (versions, startup timings, live process memory)
- 39 unit tests; Xvfb runtime verification; full build/package scripts

## v0.10 — UI solidification

- [ ] Chrome strip layout: replace the box-layout hack with a stable
      approach once confirmed on Windows (two-window dock or native toolbar
      fallback); remove the layout-keeper timer if unnecessary
- [ ] Draggable tab reordering in the strip (native reorder events)
- [ ] Custom context menu positioning tied to real mouse coordinates
- [ ] Find-in-page bar (CefBrowserHost::Find)
- [ ] Zoom controls per origin (CefBrowserHost::SetZoomLevel)
- [ ] Full keyboard navigation audit + ARIA pass on all pages

## v0.11 — privacy depth

- [ ] Third-party cookie blocking (cookie manager integration)
- [ ] Cosmetic filter injection (the parser already collects ## rules)
- [ ] Filter list updates in-app (signed/validated fetch + versioning)
- [ ] uBlock-compatible extras: $redirect=noop mapping, removeparam notes
- [ ] Per-site toggle UX in the omnibox (shield icon)

## v0.12 — extensions

- [ ] Runtime extension state introspection (chrome://extensions bridge)
- [ ] Per-extension permission display from the runtime registry
- [ ] Optional Web Store read-only viewer (no install without user export)

## v1.0 — polish and release engineering

- [ ] Installer (MSIX or NSIS) with signed binaries
- [ ] Auto-update framework (signed manifest, explicit user consent)
- [ ] Crash reporting (opt-in, minimal, documented)
- [ ] Installer-level Windows firewall/GPU checks
- [ ] Profile export/import tool

## Under consideration

- Wayland support on Linux (CEF 158 is X11-only)
- Media session integration + media key handling
- Translation of internal pages (i18n framework)
- Sync backend (self-hosted, end-to-end encrypted)
