/**
 * ODRYSS chrome UI: tab strip, omnibox, navigation, window controls.
 */
namespace ChromeUI {
  const odr = () => (window as unknown as { odryss: OdryssBridgeAPI }).odryss;

  interface OdryssBridgeAPI {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
    onEvent(fn: (name: string, data: unknown) => void): void;
    _onEvent(json: { event: string; data: unknown }): void;
    focusOmnibox(): void;
  }

  interface TabInfo {
    id: number;
    url: string;
    title: string;
    faviconPath: string;
    pinned: boolean;
    loading: boolean;
    progress: number;
    audio: boolean;
    sleeping: boolean;
    active: boolean;
    canBack: boolean;
    canForward: boolean;
  }

  let tabs: TabInfo[] = [];
  let blockedTotal = 0;

  function el<T extends HTMLElement>(id: string): T {
    return document.getElementById(id) as T;
  }

  // Fallback tab icon: inline SVG data URI (img-src allows data:), so there
  // is no extra resource request and nothing that can 404.
  const GLOBE_ICON =
      "data:image/svg+xml;utf8," + encodeURIComponent(
          '<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" ' +
          'viewBox="0 0 16 16" fill="none" stroke="#9295A5" stroke-width="1.2">' +
          '<circle cx="8" cy="8" r="6.4"/><ellipse cx="8" cy="8" rx="2.8" ry="6.4"/>' +
          '<path d="M1.6 8h12.8M2.6 4.6h10.8M2.6 11.4h10.8"/></svg>');

  /** Compact number for the privacy badge: 999 -> "999", 1234 -> "1.2k". */
  function formatCount(n: number): string {
    if (n < 1000) return String(n);
    if (n < 100000) return (n / 1000).toFixed(n < 10000 ? 1 : 0).replace(/\.0$/, "") + "k";
    return "99k+";
  }

  function setBlocked(total: number): void {
    blockedTotal = total;
    const badge = el<HTMLSpanElement>("blocked-badge");
    badge.hidden = total === 0;
    badge.textContent = formatCount(total);
    el<HTMLButtonElement>("btn-privacy").title = total > 0
        ? total.toLocaleString() + " trackers and ads blocked today - privacy settings"
        : "Ad and tracker blocking - privacy settings";
  }

  // ---------------- Tab strip ----------------

  function renderTabs(): void {
    const strip = el<HTMLDivElement>("tabstrip");
    strip.textContent = "";
    for (const t of tabs) {
      const tab = document.createElement("div");
      tab.className = "tab" + (t.active ? " active" : "") +
          (t.pinned ? " pinned" : "") + (t.sleeping ? " sleeping" : "");
      tab.dataset.id = String(t.id);
      tab.title = t.sleeping ? t.title + " (asleep)" : t.title;
      // DOM construction only: tab titles and URLs come from websites.
      const icon = document.createElement("img");
      icon.className = "favicon";
      icon.alt = "";
      // A failing favicon swaps to the built-in globe exactly once.
      icon.addEventListener("error", () => { icon.src = GLOBE_ICON; }, { once: true });
      icon.src = t.faviconPath || GLOBE_ICON;
      tab.appendChild(icon);
      if (t.audio) {
        const audio = document.createElement("span");
        audio.className = "audio";
        audio.textContent = "\u266b";
        tab.appendChild(audio);
      }
      const title = document.createElement("span");
      title.className = "title";
      title.textContent = t.title || t.url;
      tab.appendChild(title);
      if (!t.pinned) {
        const closeBtn = document.createElement("button");
        closeBtn.className = "close";
        closeBtn.title = "Close";
        closeBtn.textContent = "\u2715";
        tab.appendChild(closeBtn);
      }
      tab.addEventListener("mousedown", (e) => {
        if ((e.target as HTMLElement).classList.contains("close")) return;
        odr().request("tabs.activate", { id: t.id });
      });
      tab.addEventListener("dblclick", () => {
        odr().request("tabs.pin", { id: t.id, pinned: !t.pinned });
      });
      const close = tab.querySelector(".close") as HTMLElement | null;
      if (close) {
        close.addEventListener("mousedown", (e) => e.stopPropagation());
        close.addEventListener("click", (e) => {
          e.stopPropagation();
          odr().request("tabs.close", { id: t.id });
        });
      }
      strip.appendChild(tab);
    }
    const back = el<HTMLButtonElement>("btn-back");
    const fwd = el<HTMLButtonElement>("btn-forward");
    const active = tabs.find((t) => t.active);
    back.disabled = !active || !active.canBack;
    fwd.disabled = !active || !active.canForward;
  }

  function updateOmnibox(force = false): void {
    const active = tabs.find((t) => t.active);
    if (!active) return;
    // Never overwrite what the user is typing, except on the first paint of a
    // restored session (the omnibox may already hold focus then).
    if (!force && document.activeElement === el<HTMLInputElement>("omnibox")) return;
    const box = el<HTMLInputElement>("omnibox");
    box.value = active.url.startsWith("odrss://") ? "" :
        active.url.replace(/^https?:\/\//, "").replace(/^www\./, "");
    const star = el<HTMLButtonElement>("btn-star");
    star.classList.remove("bookmarked");
    if (!active.url.startsWith("odrss://")) {
      // Star state comes from bookmarks.changed events; check on URL change.
      odr().request("bookmarks.lookup", { url: active.url })
          .then((r) => {
            const found = (r as { found?: boolean }).found;
            star.classList.toggle("bookmarked", !!found);
          }).catch(() => { /* internal page */ });
    }
  }

  // ---------------- Omnibox + suggestions ----------------

  // Suggestions render in a native overlay popup (a small BrowserView that
  // floats above the tab content; see MainWindow::ShowSuggestPopup). The
  // chrome page owns the lifecycle: visible only while the omnibox is being
  // edited, closed on Enter/Escape/blur/navigation/tab switch/window resize.
  // suggestSeq discards stale async suggestion responses so a slow reply can
  // never reopen the popup after it has been hidden.
  let suggestTimer: number | undefined;
  let suggestSeq = 0;
  let suggestSel = -1;
  let suggestItems: string[] = [];
  let blurHideTimer: number | undefined;

  function showSuggest(items: string[]): void {
    // The suggest popup replaces an open menu (shared overlay view).
    menuOpen = false;
    menuActions = {};
    const wrap = el<HTMLDivElement>("omnibox-wrap");
    const r = wrap.getBoundingClientRect();
    // Page coordinates of the chrome strip are window DIP coordinates (the
    // strip spans the full window at 0,0).
    odr().request("chrome.showSuggest", {
      items: items,
      sel: suggestSel,
      x: Math.round(r.left),
      y: Math.round(r.bottom + 2),
      w: Math.round(r.width),
      h: Math.min(items.length * 31 + 10, 208),
    }).catch(() => { /* popup unavailable */ });
  }

  function hideSuggest(): void {
    suggestSeq++;
    suggestItems = [];
    suggestSel = -1;
    window.clearTimeout(blurHideTimer);
    blurHideTimer = undefined;
    odr().request("chrome.hideSuggest").catch(() => { /* bridge going away */ });
  }

  async function refreshSuggest(text: string): Promise<void> {
    const seq = ++suggestSeq;
    if (!text || text.length < 3) { hideSuggest(); return; }
    try {
      const list = await odr().request<string[]>("search.suggest", { query: text });
      if (seq !== suggestSeq) return;  // hidden or superseded meanwhile
      suggestItems = Array.isArray(list) ? list.slice(0, 8) : [];
      if (suggestItems.length === 0) { hideSuggest(); return; }
      showSuggest(suggestItems);
    } catch {
      if (seq === suggestSeq) hideSuggest();
    }
  }

  function navigateTo(text: string): void {
    hideSuggest();
    (el<HTMLInputElement>("omnibox") as HTMLInputElement).blur();
    odr().request("nav.omnibox", { text: text }).catch(() => { /* noop */ });
  }

  function wireOmnibox(): void {
    const box = el<HTMLInputElement>("omnibox");
    box.addEventListener("keydown", (e) => {
      if (e.key === "Enter") {
        navigateTo(box.value.trim() || "odrss://start");
      } else if (e.key === "Escape") {
        hideSuggest();
        box.blur();
        updateOmnibox();
      } else if (e.key === "ArrowDown" || e.key === "ArrowUp") {
        e.preventDefault();
        if (!suggestItems.length) return;
        const delta = e.key === "ArrowDown" ? 1 : -1;
        suggestSel = Math.max(0, Math.min(suggestItems.length - 1, suggestSel + delta));
        odr().request("chrome.suggestSel", { sel: suggestSel }).catch(() => {});
        box.value = suggestItems[suggestSel];
      }
    });
    box.addEventListener("input", () => {
      window.clearTimeout(suggestTimer);
      suggestTimer = window.setTimeout(() => refreshSuggest(box.value.trim()), 180);
    });
    box.addEventListener("focus", () => {
      // Cancel a pending blur-hide (rapid omnibox re-entry).
      window.clearTimeout(blurHideTimer);
      blurHideTimer = undefined;
      box.select();
    });
    // Clicking anything else (page, tab strip, buttons) closes the popup.
    // The short delay lets a click on a suggestion inside the overlay land
    // first (the overlay cannot take OS focus, but stay defensive).
    box.addEventListener("blur", () => {
      window.clearTimeout(blurHideTimer);
      blurHideTimer = window.setTimeout(() => hideSuggest(), 160);
    });
    // A window resize invalidates the popup position; close instead of
    // showing a stale rectangle.
    window.addEventListener("resize", () => hideSuggest());
  }

  // ---------------- Bookmarks bar ----------------

  /** Bookmark URLs come from websites: never feed javascript:/data: etc. to
   *  the privileged navigation call. */
  function isSafeUrl(url: string): boolean {
    try {
      const p = new URL(url).protocol;
      return p === "http:" || p === "https:" || p === "odrss:" || p === "file:";
    } catch {
      return false;
    }
  }

  async function renderBookmarkBar(): Promise<void> {
    const bar = el<HTMLDivElement>("bookmarkbar");
    const settings = await odr().request<Record<string, string>>("settings.getAll");
    bar.hidden = settings["appearance.show_bookmark_bar"] !== "1";
    if (bar.hidden) return;
    const tree = await odr().request<{ children: BookmarkNode[] }>("bookmarks.tree");
    const barFolder = (tree.children || []).find((c) => c.id === 1);
    bar.textContent = "";
    for (const b of (barFolder?.children || []) as BookmarkNode[]) {
      const btn = document.createElement("button");
      btn.textContent = b.title || b.url;
      btn.title = b.url;
      btn.addEventListener("click", () => {
        if (isSafeUrl(b.url)) navigateTo(b.url);
      });
      bar.appendChild(btn);
    }
  }

  interface BookmarkNode {
    id: number; type: number; title: string; url: string;
    children?: BookmarkNode[];
  }

  // ---------------- Update banner pill ----------------

  interface UpdaterStatus {
    state: string;
    currentVersion: string;
    notify: boolean;
    snoozedVersion: string;
    available: { version: string };
  }

  function renderUpdatePill(s: UpdaterStatus): void {
    const pill = el<HTMLButtonElement>("update-pill");
    const showable =
        (s.state === "available" || s.state === "staged") &&
        s.available && s.available.version &&
        s.notify &&
        s.snoozedVersion !== s.available.version;
    if (!showable) {
      pill.hidden = true;
      return;
    }
    pill.hidden = false;
    pill.textContent = s.state === "staged"
        ? "Update " + s.available.version + " ready"
        : "Update " + s.available.version + " available";
    pill.classList.toggle("staged", s.state === "staged");
  }

  // ---------------- Menus ----------------

  // The main menu is drawn by a native overlay popup (the same overlay
  // BrowserView as the omnibox suggestions): this strip is only 76px tall and
  // a DOM menu inside it would be clipped. This page owns the item list and
  // the actions; the overlay only paints rows and reports clicks by id.
  interface MenuItem {
    id?: string; label?: string; accel?: string; sep?: boolean; action?: () => void;
  }

  let menuOpen = false;
  let menuActions: Record<string, () => void> = {};
  let menuBlurTimer: number | undefined;

  function closeMenus(): void {
    window.clearTimeout(menuBlurTimer);
    menuBlurTimer = undefined;
    if (!menuOpen) return;
    menuOpen = false;
    menuActions = {};
    odr().request("chrome.hideMenu").catch(() => { /* bridge going away */ });
  }

  function openMenu(items: MenuItem[], anchor: HTMLElement): void {
    hideSuggest();
    menuActions = {};
    const wire: Array<{ id?: string; label?: string; accel?: string; sep?: boolean }> = [];
    items.forEach((item, i) => {
      if (item.sep) { wire.push({ sep: true }); return; }
      const id = "m" + i;
      if (item.action) menuActions[id] = item.action;
      wire.push({ id: id, label: item.label || "", accel: item.accel || "" });
    });
    const rows = wire.filter((w) => !w.sep).length;
    const seps = wire.length - rows;
    const w = 240;
    const h = rows * 31 + seps * 9 + 10;
    const r = anchor.getBoundingClientRect();
    // Right edge aligned with the button, clamped so the menu never starts
    // left of the window (native clamps again against the real window size).
    const x = Math.max(4, Math.round(r.right - w));
    menuOpen = true;
    odr().request("chrome.showMenu", {
      items: wire, x: x, y: Math.round(r.bottom + 6), w: w, h: h,
    }).catch(() => { menuOpen = false; });
  }

  function showMainMenu(): void {
    openMenu([
      { label: "New tab", accel: "Ctrl+T", action: () => odr().request("tabs.create", { url: "odrss://start" }) },
      { label: "New window", action: () => odr().request("window.newWindow", { private: false }) },
      { label: "New private window", action: () => odr().request("window.newWindow", { private: true }) },
      { sep: true },
      { label: "History", accel: "Ctrl+H", action: () => odr().request("tabs.create", { url: "odrss://history" }) },
      { label: "Bookmarks", action: () => odr().request("tabs.create", { url: "odrss://bookmarks" }) },
      { label: "Downloads", accel: "Ctrl+J", action: () => odr().request("tabs.create", { url: "odrss://downloads" }) },
      { label: "Telegram side panel", action: () => odr().request("telegram.toggle") },
      { label: "Signal (unofficial)", action: () => odr().request("tabs.create", { url: "odrss://signal" }) },
      { label: "Extensions", action: () => odr().request("tabs.create", { url: "odrss://extensions" }) },
      { label: "Check for updates\u2026", action: () => {
          odr().request("updater.checkNow").catch(() => { /* noop */ });
          odr().request("tabs.create", { url: "odrss://settings" });
        } },
      { label: "Diagnostics", action: () => odr().request("tabs.create", { url: "odrss://diagnostics" }) },
      { sep: true },
      { label: "Settings", action: () => odr().request("tabs.create", { url: "odrss://settings" }) },
      { label: "Exit", action: () => odr().request("window.close") },
    ], el<HTMLButtonElement>("btn-menu"));
  }

  function onMenuPick(id: string): void {
    const action = menuActions[id];
    closeMenus();
    if (action) action();
  }

  // Page context menus are native (ClientHandler::OnBeforeContextMenu).

  // ---------------- Find in page ----------------

  // The find row is part of this page, but the chrome strip is a fixed-height
  // BrowserView: opening it asks native to grow the strip (find.open), and
  // native closes it on tab switches (find.closed event).
  let findOpen = false;
  let findText = "";

  function setFindCount(text: string): void {
    el<HTMLSpanElement>("find-count").textContent = text;
  }

  function openFind(): void {
    el<HTMLDivElement>("findbar").hidden = false;
    if (!findOpen) {
      findOpen = true;
      findText = "";
      setFindCount("");
      odr().request("find.open").catch(() => { /* bridge going away */ });
    }
    const input = el<HTMLInputElement>("find-input");
    window.setTimeout(() => { input.focus(); input.select(); }, 0);
  }

  function hideFindBar(): void {
    findOpen = false;
    findText = "";
    el<HTMLDivElement>("findbar").hidden = true;
    setFindCount("");
  }

  function closeFind(): void {
    if (!findOpen) return;
    hideFindBar();
    odr().request("find.close").catch(() => { /* bridge going away */ });
  }

  function runFind(forward: boolean, findNext: boolean): void {
    if (!findOpen) return;
    const input = el<HTMLInputElement>("find-input");
    const text = input.value;
    // Enter/Shift+Enter step through matches of the same query; typing
    // starts a new find session from the first match.
    const next = findNext && text === findText;
    findText = text;
    if (!text) setFindCount("");
    odr().request("find.query", {
      text: text, forward: forward, findNext: next, matchCase: false,
    }).catch(() => { /* no active page */ });
  }

  function wireFindBar(): void {
    const input = el<HTMLInputElement>("find-input");
    input.addEventListener("input", () => runFind(true, false));
    input.addEventListener("keydown", (e) => {
      if (e.key === "Enter") {
        e.preventDefault();
        runFind(!e.shiftKey, true);
      } else if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        closeFind();
      }
    });
    el<HTMLButtonElement>("find-next").addEventListener("click", () => {
      input.focus();
      runFind(true, true);
    });
    el<HTMLButtonElement>("find-prev").addEventListener("click", () => {
      input.focus();
      runFind(false, true);
    });
    el<HTMLButtonElement>("find-close").addEventListener("click", () => closeFind());
  }

  // ---------------- Toast ----------------

  let toastTimer: number | undefined;
  function toast(message: string): void {
    const t = el<HTMLDivElement>("toast");
    t.textContent = message;
    t.hidden = false;
    window.clearTimeout(toastTimer);
    toastTimer = window.setTimeout(() => { t.hidden = true; }, 4000);
  }

  // ---------------- Events from native ----------------

  function wireEvents(): void {
    odr().onEvent((name, data) => {
      const d = data as Record<string, unknown>;
      switch (name) {
        case "tabs.list":
          hideSuggest();
          closeMenus();
          tabs = (data as unknown as TabInfo[]) || [];
          renderTabs();
          updateOmnibox();
          break;
        case "tabs.activated":
          hideSuggest();
          closeMenus();
          renderTabs();
          updateOmnibox();
          break;
        case "tabs.title":
        case "tabs.url":
        case "tabs.loading":
        case "tabs.progress":
        case "tabs.audio":
        case "tabs.favicon":
        case "tabs.slept": {
          const tab = d.tab as TabInfo | undefined;
          if (tab) {
            const idx = tabs.findIndex((t) => t.id === tab.id);
            if (idx >= 0) tabs[idx] = tab;
            renderTabs();
            updateOmnibox();
            // Any load state change on the edited tab ends the edit session.
            if (tab.active) hideSuggest();
          }
          break;
        }
        case "suggest.pick": {
          // Item clicked inside the overlay popup.
          const idx = Number(d.index);
          if (suggestItems[idx] !== undefined) {
            navigateTo(suggestItems[idx]);
          }
          break;
        }
        case "privacy.blocked": {
          setBlocked(Number(d.total) || 0);
          break;
        }
        case "contextmenu.dismissed":
          break;
        case "menu.pick":
          onMenuPick(String(d.id || ""));
          break;
        case "downloads.progress":
          if (Number(d.state) === 1) {
            toast("Download complete: " + String(d.fileName || d.path));
          }
          break;
        case "bookmarks.changed":
          renderBookmarkBar();
          updateOmnibox();
          break;
        case "settings.changed":
          renderBookmarkBar();
          break;
        case "updater.state":
          renderUpdatePill(data as unknown as UpdaterStatus);
          break;
        case "permissions.prompt": {
          const origin = String(d.origin || "");
          const id = Number(d.id);
          toast("Permission request from " + origin + " (id " + id + ")");
          break;
        }
        case "find.result": {
          if (!findOpen) break;
          const total = Number(d.count) || 0;
          const ordinal = Number(d.ordinal) || 0;
          const text = el<HTMLInputElement>("find-input").value;
          // CEF can report 0 as the active ordinal for the first result of a
          // new session even though the first match is selected; show 1 then.
          const shown = total > 0 ? Math.max(ordinal, 1) : 0;
          setFindCount(total === 0
              ? (text ? "No results" : "")
              : shown + "/" + total);
          break;
        }
        case "find.closed":
          // Native closed the bar (tab switch, page navigation).
          hideFindBar();
          break;
        case "zoom.changed": {
          const host = String(d.host || "");
          toast("Zoom " + String(d.percent) + "%" + (host ? " - " + host : ""));
          break;
        }
        default:
          break;
      }
    });
  }

  // ---------------- Init ----------------

  function wireButtons(): void {
    el<HTMLButtonElement>("btn-back").addEventListener("click", () => odr().request("nav.back"));
    el<HTMLButtonElement>("btn-forward").addEventListener("click", () => odr().request("nav.forward"));
    el<HTMLButtonElement>("btn-reload").addEventListener("click", () => odr().request("nav.reload"));
    el<HTMLButtonElement>("btn-home").addEventListener("click", () => odr().request("nav.home"));
    el<HTMLButtonElement>("btn-star").addEventListener("click", () => {
      odr().request("bookmarks.toggleCurrent").then(() => renderBookmarkBar());
    });
    el<HTMLButtonElement>("btn-privacy").addEventListener("click", () =>
        odr().request("tabs.create", { url: "odrss://settings" }));
    el<HTMLButtonElement>("btn-downloads").addEventListener("click", () =>
        odr().request("tabs.create", { url: "odrss://downloads" }));
    el<HTMLButtonElement>("btn-extensions").addEventListener("click", () =>
        odr().request("tabs.create", { url: "odrss://extensions" }));
    el<HTMLButtonElement>("btn-menu").addEventListener("click", (e) => {
      e.stopPropagation();
      if (menuOpen) closeMenus(); else showMainMenu();
    });
    el<HTMLButtonElement>("update-pill").addEventListener("click", () => {
      // Start a check (deduplicated natively by the updater) and open the
      // updates UI. The pill only renders when an update is available/staged.
      odr().request("updater.checkNow").catch(() => { /* noop */ });
      odr().request("tabs.create", { url: "odrss://settings" });
    });
    el<HTMLDivElement>("btn-min").addEventListener("click", () => odr().request("window.minimize"));
    el<HTMLButtonElement>("btn-max").addEventListener("click", () => odr().request("window.toggleMaximize"));
    el<HTMLButtonElement>("btn-close").addEventListener("click", () => odr().request("window.close"));
    el<HTMLButtonElement>("newtab").addEventListener("click", () =>
        odr().request("tabs.create", { url: "odrss://start" }));
    // Frameless dragging for the empty tab-strip area and the title strip.
    //
    // The native move loop must NOT start on mousedown: it runs until the
    // button is released, so it would swallow the second click of a
    // double-click and make double-click-to-maximize unreachable. Arm on
    // mousedown and start the move only once the pointer actually moves.
    const armWindowDrag = (target: HTMLElement): void => {
      let armed = false;
      let originX = 0;
      let originY = 0;
      let lastDownMs = 0;
      let lastDownX = 0;
      let lastDownY = 0;
      target.addEventListener("mousedown", (e) => {
        if (e.button !== 0) return;
        hideSuggest();
        // Double-clicking the strip maximizes/restores, like a title bar.
        // Detected from mousedown rather than the dblclick event: the native
        // move loop and the window's click-count synthesis make dblclick
        // unreliable here, and one detection path means no double toggle.
        const now = Date.now();
        if (now - lastDownMs <= 500 && Math.abs(e.screenX - lastDownX) <= 4 &&
            Math.abs(e.screenY - lastDownY) <= 4) {
          lastDownMs = 0;
          armed = false;
          odr().request("window.toggleMaximize");
          return;
        }
        lastDownMs = now;
        lastDownX = e.screenX;
        lastDownY = e.screenY;
        armed = true;
        originX = e.clientX;
        originY = e.clientY;
      });
      document.addEventListener("mousemove", (e) => {
        if (!armed) return;
        if (Math.abs(e.clientX - originX) < 4 &&
            Math.abs(e.clientY - originY) < 4) {
          return;
        }
        armed = false;  // one move loop per press
        odr().request("window.beginDrag");
      });
      document.addEventListener("mouseup", () => { armed = false; });
    };
    armWindowDrag(el<HTMLDivElement>("strip-spacer"));
    armWindowDrag(el<HTMLDivElement>("dragbar"));
    document.addEventListener("keydown", (e) => {
      const ctrl = e.ctrlKey || e.metaKey;
      if (ctrl && !e.altKey && (e.key === "f" || e.key === "F")) {
        e.preventDefault();
        closeMenus();
        openFind();
        return;
      }
      if (ctrl && !e.altKey) {
        if (e.key === "+" || e.key === "=") {
          e.preventDefault();
          odr().request("zoom.change", { direction: 1 }).catch(() => {});
          return;
        }
        if (e.key === "-" || e.key === "_") {
          e.preventDefault();
          odr().request("zoom.change", { direction: -1 }).catch(() => {});
          return;
        }
        if (e.key === "0") {
          e.preventDefault();
          odr().request("zoom.change", { direction: 0 }).catch(() => {});
          return;
        }
      }
      if (e.key === "Escape") {
        closeMenus();
        if (findOpen) closeFind();
      }
    });
    // Clicking into page content (another BrowserView) blurs this document.
    // The short delay lets a click on the overlay menu land first.
    window.addEventListener("blur", () => {
      window.clearTimeout(menuBlurTimer);
      menuBlurTimer = window.setTimeout(() => closeMenus(), 160);
    });
    window.addEventListener("resize", () => closeMenus());
    document.addEventListener("mousedown", (e) => {
      const t = e.target as HTMLElement;
      if (!t.closest("#btn-menu")) {
        closeMenus();
      }
    });
  }

  async function init(): Promise<void> {
    wireButtons();
    wireOmnibox();
    wireFindBar();
    // Ctrl+F handled natively in page content asks this page to open the bar.
    document.addEventListener("odryss-find-open", () => openFind());
    wireEvents();
    try {
      const settings = await odr().request<Record<string, string>>("settings.getAll");
      if (settings["appearance.animations"] === "0") {
        document.body.classList.add("animations-off");
      }
      const status = await odr().request<{ blockedToday: number }>("privacy.status");
      setBlocked(status.blockedToday || 0);
      // Pull the initial tab list (events fired before this page loaded).
      const initial = await odr().request<Array<Record<string, unknown>>>("tabs.list");
      // Native reports the real active tab (TabManager::ActiveTabId); the
      // state/pinned fields must never be used to guess it. Fall back to the
      // first tab only if an older native build omits the flag entirely.
      const list = (initial || []).map((t) => ({
        id: Number(t.id),
        url: String(t.url || ""),
        title: String(t.title || ""),
        faviconPath: String(t.faviconPath || ""),
        pinned: !!t.pinned,
        loading: t.loading !== undefined ? !!t.loading : Number(t.state) === 1,
        progress: t.progress !== undefined ? Number(t.progress) : -1,
        audio: !!t.audio,
        sleeping: t.sleeping !== undefined ? !!t.sleeping : Number(t.state) === 2,
        active: !!t.active,
        canBack: !!t.canBack,
        canForward: !!t.canForward,
      }));
      if (list.length > 0 && !list.some((t) => t.active) &&
          (initial || []).every((t) => t.active === undefined)) {
        list[0].active = true;
      }
      tabs = list;
      renderTabs();
      updateOmnibox(true);

    } catch { /* first paint before bridge ready */ }
    await renderBookmarkBar();
    // Pick up an update offer that fired before the chrome UI loaded.
    try {
      const status = await odr().request<UpdaterStatus>("updater.status");
      renderUpdatePill(status);
    } catch { /* updater not ready */ }
    // If the previous run ended abruptly, native restored its tabs; say so
    // once (the notice is consumed by the first chrome UI that asks).
    try {
      const notice = await odr().request<{ crashed: boolean }>("session.takeCrashNotice");
      if (notice && notice.crashed) {
        toast("ODRYSS closed unexpectedly - your tabs were restored.");
      }
    } catch { /* older native build */ }
  }

  document.addEventListener("DOMContentLoaded", () => { void init(); });
}
