/**
 * ODRYSS start page: search, top sites, bookmarks tiles, privacy note.
 */
namespace StartPage {
  const odr = () => (window as unknown as { odryss: Bridge }).odryss;

  interface Bridge {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
    onEvent(fn: (name: string, data: unknown) => void): void;
    _onEvent(json: { event: string; data: unknown }): void;
    focusOmnibox(): void;
  }

  interface Entry { url: string; title: string; }
  interface BookmarkNode {
    id: number; type: number; title: string; url: string;
    children?: BookmarkNode[];
  }

  function hostOf(url: string): string {
    try {
      return new URL(url).hostname.replace(/^www\./, "");
    } catch {
      return url;
    }
  }

  function letter(url: string): string {
    const host = hostOf(url);
    return host ? host[0].toUpperCase() : "#";
  }

  function faviconFor(url: string): string {
    const host = hostOf(url);
    return "odrss://favicons/" + host.replace(/[^a-z0-9.-]/gi, "_") + ".png";
  }

  /**
   * Only these schemes may be opened from a tile. Entries come from history
   * and bookmarks, i.e. from websites, so javascript:/data:/blob: etc. must
   * never reach the privileged navigation call.
   */
  function isSafeUrl(url: string): boolean {
    try {
      const p = new URL(url).protocol;
      return p === "http:" || p === "https:" || p === "odrss:" || p === "file:";
    } catch {
      return false;
    }
  }

  function navigate(url: string): void {
    if (!isSafeUrl(url)) return;
    odr().request("nav.omnibox", { text: url }).catch(() => { /* noop */ });
  }

  /** Builds one tile with DOM APIs only: website-controlled strings are
   *  assigned through textContent / properties, never parsed as HTML. */
  function buildTile(e: Entry): HTMLDivElement {
    const tile = document.createElement("div");
    tile.className = "tile";
    tile.title = e.url;
    tile.tabIndex = 0;
    tile.setAttribute("role", "link");

    const glyph = document.createElement("div");
    glyph.className = "glyph";
    const img = document.createElement("img");
    img.alt = "";
    img.addEventListener("error", () => {
      // Fall back to the first letter of the host (plain text node).
      glyph.textContent = letter(e.url);
    }, { once: true });
    img.src = faviconFor(e.url);
    glyph.appendChild(img);

    const label = document.createElement("div");
    label.className = "label";
    label.textContent = e.title || hostOf(e.url);

    tile.appendChild(glyph);
    tile.appendChild(label);
    tile.addEventListener("click", () => navigate(e.url));
    tile.addEventListener("keydown", (ev) => {
      if (ev.key === "Enter" || ev.key === " ") {
        ev.preventDefault();
        navigate(e.url);
      }
    });
    return tile;
  }

  async function renderTiles(): Promise<void> {
    const tiles = document.getElementById("tiles") as HTMLDivElement;
    const seen = new Set<string>();
    const entries: Entry[] = [];

    // Bookmarks bar first.
    const tree = await odr().request<{ children: BookmarkNode[] }>("bookmarks.tree");
    const bar = (tree.children || []).find((c) => c.id === 1);
    for (const b of (bar?.children || []) as BookmarkNode[]) {
      if (b.type === 1 && isSafeUrl(b.url) && !seen.has(b.url) && entries.length < 8) {
        seen.add(b.url);
        entries.push({ url: b.url, title: b.title || hostOf(b.url) });
      }
    }
    // Then top sites from history.
    const top = await odr().request<Entry[]>("history.top", { limit: 12 });
    for (const e of top as Entry[]) {
      if (isSafeUrl(e.url) && !seen.has(e.url) && entries.length < 8) {
        seen.add(e.url);
        entries.push({ url: e.url, title: e.title || hostOf(e.url) });
      }
    }

    tiles.textContent = "";
    for (const e of entries) {
      tiles.appendChild(buildTile(e));
    }
    if (!entries.length) {
      const empty = document.createElement("div");
      empty.className = "label";
      empty.textContent = "Your most visited sites will appear here.";
      tiles.appendChild(empty);
    }
  }

  async function renderPrivacyNote(): Promise<void> {
    const note = document.getElementById("blocked-note") as HTMLSpanElement;
    try {
      const status = await odr().request<{ blockedToday: number; hasRules: boolean }>(
          "privacy.status");
      if (status.hasRules) {
        note.textContent = status.blockedToday > 0
            ? status.blockedToday + " trackers and ads blocked today"
            : "Ad and tracker blocking active";
      } else {
        note.textContent = "No filter lists loaded (Settings > Privacy)";
      }
    } catch {
      note.textContent = "";
    }
  }

  function wireSearch(): void {
    const form = document.getElementById("searchform") as HTMLFormElement;
    const box = document.getElementById("search") as HTMLInputElement;
    form.addEventListener("submit", (e) => {
      e.preventDefault();
      const text = box.value.trim();
      if (text) navigate(text);
    });
  }

  document.addEventListener("DOMContentLoaded", () => {
    wireSearch();
    void renderTiles();
    void renderPrivacyNote();
  });
}
