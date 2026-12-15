"use strict";
/**
 * ODRYSS history page.
 */
var HistoryPage;
(function (HistoryPage) {
    const odr = () => window.odryss;
    function div(cls, text) {
        const d = document.createElement("div");
        d.className = cls;
        d.textContent = text; // text only: titles/URLs are website-controlled
        return d;
    }
    function fmtTime(ms) {
        const d = new Date(ms);
        return d.toLocaleDateString() + " " + d.toLocaleTimeString();
    }
    async function render(query) {
        const list = document.getElementById("list");
        const entries = (await odr().request(query ? "history.search" : "history.recent", query ? { query: query } : { limit: 500 }));
        list.textContent = "";
        if (!entries.length) {
            list.appendChild(div("empty", "No history entries."));
            return;
        }
        for (const e of entries) {
            const row = document.createElement("div");
            row.className = "list-row";
            const info = document.createElement("div");
            info.style.flex = "1";
            info.style.minWidth = "0";
            info.appendChild(div("title", e.title || e.url));
            info.appendChild(div("sub", e.url));
            row.appendChild(info);
            row.appendChild(div("sub", fmtTime(e.lastVisit) + " \u00b7 " + String(e.visits) + " visits"));
            const del = document.createElement("button");
            del.className = "btn";
            del.textContent = "remove";
            del.addEventListener("click", async () => {
                await odr().request("history.remove", { url: e.url });
                void render(document.getElementById("q").value);
            });
            row.appendChild(del);
            list.appendChild(row);
        }
    }
    document.addEventListener("DOMContentLoaded", () => {
        const q = document.getElementById("q");
        let timer;
        q.addEventListener("input", () => {
            window.clearTimeout(timer);
            timer = window.setTimeout(() => void render(q.value.trim()), 200);
        });
        document.getElementById("clear-hour").addEventListener("click", async () => {
            await odr().request("history.clear", { range: "hour" });
            q.value = "";
            void render("");
        });
        document.getElementById("clear-day").addEventListener("click", async () => {
            await odr().request("history.clear", { range: "day" });
            q.value = "";
            void render("");
        });
        document.getElementById("clear-all").addEventListener("click", async () => {
            await odr().request("history.clear", { range: "all" });
            q.value = "";
            void render("");
        });
        void render("");
    });
})(HistoryPage || (HistoryPage = {}));
