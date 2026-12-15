"use strict";
/**
 * ODRYSS bookmark manager page.
 */
var BookmarksPage;
(function (BookmarksPage) {
    const odr = () => window.odryss;
    /** Only web/internal URLs may be opened from a bookmark entry. */
    function isSafeUrl(url) {
        try {
            const p = new URL(url).protocol;
            return p === "http:" || p === "https:" || p === "odrss:" || p === "file:";
        }
        catch {
            return false;
        }
    }
    function open(url) {
        if (!isSafeUrl(url))
            return;
        void odr().request("tabs.create", { url: url, background: false });
    }
    function div(cls, text) {
        const d = document.createElement("div");
        d.className = cls;
        d.textContent = text; // text only: titles/URLs are website-controlled
        return d;
    }
    /** Title + URL block for a bookmark row (DOM-built, no HTML parsing). */
    function textBlock(n) {
        const box = document.createElement("div");
        box.style.flex = "1";
        box.style.minWidth = "0";
        box.appendChild(div("title", n.title));
        box.appendChild(div("sub", n.url));
        return box;
    }
    function makeClickable(row, url) {
        row.classList.add("clickable");
        row.tabIndex = 0;
        row.setAttribute("role", "link");
        row.addEventListener("click", () => open(url));
        row.addEventListener("keydown", (e) => {
            if (e.key === "Enter" && e.target === row)
                open(url);
        });
    }
    function renderNodes(parent, nodes, depth) {
        for (const n of nodes) {
            const row = document.createElement("div");
            row.className = "list-row";
            row.style.paddingLeft = (12 + depth * 22) + "px";
            if (n.type === 0) {
                const t = div("title", n.title);
                t.style.fontWeight = "600";
                t.style.flex = "1";
                row.appendChild(t);
            }
            else {
                row.appendChild(textBlock(n));
                makeClickable(row, n.url);
            }
            const edit = document.createElement("button");
            edit.className = "btn";
            edit.textContent = "edit";
            edit.addEventListener("click", async (e) => {
                e.stopPropagation();
                const title = window.prompt("Title:", n.title) || n.title;
                const url = n.type === 1
                    ? (window.prompt("URL:", n.url) || n.url) : n.url;
                await odr().request("bookmarks.update", { id: n.id, title: title, url: url });
                void renderTree();
            });
            const del = document.createElement("button");
            del.className = "btn";
            del.textContent = "delete";
            del.addEventListener("click", async (e) => {
                e.stopPropagation();
                await odr().request("bookmarks.remove", { id: n.id });
                void renderTree();
            });
            const actions = document.createElement("div");
            actions.className = "actions";
            actions.appendChild(edit);
            actions.appendChild(del);
            row.appendChild(actions);
            parent.appendChild(row);
            if (n.children && n.children.length) {
                renderNodes(parent, n.children, depth + 1);
            }
        }
    }
    async function renderTree() {
        const q = document.getElementById("q").value.trim();
        const tree = document.getElementById("tree");
        if (q) {
            const results = await odr().request("bookmarks.search", { query: q });
            tree.textContent = "";
            if (!results.length) {
                tree.appendChild(div("empty", "No matches."));
                return;
            }
            for (const n of results) {
                const row = document.createElement("div");
                row.className = "list-row";
                row.appendChild(textBlock(n));
                makeClickable(row, n.url);
                tree.appendChild(row);
            }
            return;
        }
        const data = await odr().request("bookmarks.tree");
        tree.textContent = "";
        renderNodes(tree, data.children || [], 0);
    }
    document.addEventListener("DOMContentLoaded", () => {
        let timer;
        document.getElementById("q").addEventListener("input", () => {
            window.clearTimeout(timer);
            timer = window.setTimeout(() => void renderTree(), 200);
        });
        document.getElementById("b-export").addEventListener("click", async () => {
            // The bridge JSON.parse()s native replies, so bookmarks.tree arrives as
            // an object; serialize it back to text for the file.
            const tree = await odr().request("bookmarks.tree");
            const text = typeof tree === "string" ? tree : JSON.stringify(tree, null, 2);
            const blob = new Blob([text], { type: "application/json" });
            const url = URL.createObjectURL(blob);
            const a = document.createElement("a");
            a.href = url;
            a.download = "odryss-bookmarks.json";
            document.body.appendChild(a);
            a.click();
            document.body.removeChild(a);
            window.setTimeout(() => URL.revokeObjectURL(url), 1000);
        });
        document.getElementById("b-import").addEventListener("click", async () => {
            const text = window.prompt("Paste exported JSON:");
            if (!text)
                return;
            const n = await odr().request("bookmarks.import", { json: text });
            window.alert("Imported " + String(n) + " entries.");
            void renderTree();
        });
        void renderTree();
    });
})(BookmarksPage || (BookmarksPage = {}));
