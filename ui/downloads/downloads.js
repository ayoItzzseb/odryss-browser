"use strict";
/**
 * ODRYSS downloads page: live list with pause/resume/cancel/retry.
 */
var DownloadsPage;
(function (DownloadsPage) {
    const odr = () => window.odryss;
    const STATE_LABELS = ["In progress", "Done", "Canceled", "Failed"];
    function div(cls, text) {
        const d = document.createElement("div");
        d.className = cls;
        d.textContent = text; // text only: file names/paths derive from websites
        return d;
    }
    function fmtBytes(n) {
        if (n < 0)
            return "?";
        if (n < 1024)
            return n + " B";
        if (n < 1048576)
            return (n / 1024).toFixed(1) + " KB";
        if (n < 1073741824)
            return (n / 1048576).toFixed(1) + " MB";
        return (n / 1073741824).toFixed(2) + " GB";
    }
    function fileName(path) {
        const parts = path.split(/[\\/]/);
        return parts[parts.length - 1] || path;
    }
    async function render() {
        const list = document.getElementById("list");
        const items = await odr().request("downloads.list", { limit: 100 });
        list.textContent = "";
        if (!items.length) {
            list.appendChild(div("empty", "No downloads yet."));
            return;
        }
        for (const item of items) {
            const pct = item.total > 0
                ? Math.round((item.received / item.total) * 100) : 0;
            const row = document.createElement("div");
            row.className = "list-row";
            const info = document.createElement("div");
            info.style.flex = "1";
            info.style.minWidth = "0";
            info.appendChild(div("title", fileName(item.path)));
            info.appendChild(div("sub", item.path));
            info.appendChild(div("sub", STATE_LABELS[item.state] +
                (item.state === 0 ? " \u2014 " + fmtBytes(item.received) +
                    (item.total > 0 ? " / " + fmtBytes(item.total) + " (" + pct + "%)" : "")
                    : "")));
            row.appendChild(info);
            const actions = document.createElement("div");
            actions.className = "actions";
            if (item.state === 0) {
                actions.appendChild(actionBtn("pause", () => odr().request("downloads.pause", { id: item.id })));
                actions.appendChild(actionBtn("resume", () => odr().request("downloads.resume", { id: item.id })));
                actions.appendChild(actionBtn("cancel", () => odr().request("downloads.cancel", { id: item.id })));
            }
            else {
                actions.appendChild(actionBtn("open folder", () => odr().request("downloads.openFolder", { id: item.id })));
                if (item.state !== 1) {
                    actions.appendChild(actionBtn("retry", () => odr().request("downloads.retry", { id: item.id })));
                }
                actions.appendChild(actionBtn("remove", () => odr().request("downloads.remove", { id: item.id })));
            }
            row.appendChild(actions);
            list.appendChild(row);
        }
    }
    function actionBtn(label, fn) {
        const b = document.createElement("button");
        b.className = "btn";
        b.textContent = label;
        b.addEventListener("click", () => { void fn(); });
        return b;
    }
    document.addEventListener("DOMContentLoaded", () => {
        odr().onEvent((name) => {
            if (name === "downloads.progress")
                void render();
        });
        void render();
        window.setInterval(() => { void render(); }, 1500);
    });
})(DownloadsPage || (DownloadsPage = {}));
