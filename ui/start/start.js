"use strict";
/**
 * ODRYSS start page: search, top sites, bookmarks tiles, privacy note.
 */
var StartPage;
(function (StartPage) {
    const odr = () => window.odryss;
    function hostOf(url) {
        try {
            return new URL(url).hostname.replace(/^www\./, "");
        }
        catch {
            return url;
        }
    }
    function letter(url) {
        const host = hostOf(url);
        return host ? host[0].toUpperCase() : "#";
    }
    function faviconFor(url) {
        const host = hostOf(url);
        return "odrss://favicons/" + host.replace(/[^a-z0-9.-]/gi, "_") + ".png";
    }
    /**
     * Only these schemes may be opened from a tile. Entries come from history
     * and bookmarks, i.e. from websites, so javascript:/data:/blob: etc. must
     * never reach the privileged navigation call.
     */
    function isSafeUrl(url) {
        try {
            const p = new URL(url).protocol;
            return p === "http:" || p === "https:" || p === "odrss:" || p === "file:";
        }
        catch {
            return false;
        }
    }
    function navigate(url) {
        if (!isSafeUrl(url))
            return;
        odr().request("nav.omnibox", { text: url }).catch(() => { });
    }
    /** Builds one tile with DOM APIs only: website-controlled strings are
     *  assigned through textContent / properties, never parsed as HTML. */
    function buildTile(e) {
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
    async function renderTiles() {
        const tiles = document.getElementById("tiles");
        const seen = new Set();
        const entries = [];
        // Bookmarks bar first.
        const tree = await odr().request("bookmarks.tree");
        const bar = (tree.children || []).find((c) => c.id === 1);
        for (const b of (bar?.children || [])) {
            if (b.type === 1 && isSafeUrl(b.url) && !seen.has(b.url) && entries.length < 8) {
                seen.add(b.url);
                entries.push({ url: b.url, title: b.title || hostOf(b.url) });
            }
        }
        // Then top sites from history.
        const top = await odr().request("history.top", { limit: 12 });
        for (const e of top) {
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
    async function renderPrivacyNote() {
        const note = document.getElementById("blocked-note");
        try {
            const status = await odr().request("privacy.status");
            if (status.hasRules) {
                note.textContent = status.blockedToday > 0
                    ? status.blockedToday + " trackers and ads blocked today"
                    : "Ad and tracker blocking active";
            }
            else {
                note.textContent = "No filter lists loaded (Settings > Privacy)";
            }
        }
        catch {
            note.textContent = "";
        }
    }
    function wireSearch() {
        const form = document.getElementById("searchform");
        const box = document.getElementById("search");
        form.addEventListener("submit", (e) => {
            e.preventDefault();
            const text = box.value.trim();
            if (text)
                navigate(text);
        });
    }
    document.addEventListener("DOMContentLoaded", () => {
        wireSearch();
        void renderTiles();
        void renderPrivacyNote();
    });
})(StartPage || (StartPage = {}));
