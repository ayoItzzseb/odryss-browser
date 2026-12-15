"use strict";
/**
 * ODRYSS extensions page: lists installed extensions, toggles them,
 * imports unpacked MV2/MV3 folders and removes them.
 */
var ExtensionsPage;
(function (ExtensionsPage) {
    const odr = () => window.odryss;
    async function render() {
        const list = await odr().request("extensions.list");
        const box = document.getElementById("ext-list");
        box.textContent = "";
        const empty = document.getElementById("ext-empty");
        empty.hidden = list.length > 0;
        for (const e of list) {
            const row = document.createElement("div");
            row.className = "ext-row";
            const head = document.createElement("div");
            head.className = "ext-head";
            const name = document.createElement("span");
            name.className = "ext-name";
            name.textContent = e.name || e.id;
            const meta = document.createElement("span");
            meta.className = "ext-meta";
            meta.textContent = "v" + (e.version || "?") + " \u00b7 MV" +
                String(e.manifestVersion) + (e.enabled ? "" : " \u00b7 disabled");
            head.appendChild(name);
            head.appendChild(meta);
            row.appendChild(head);
            if (e.error) {
                const err = document.createElement("div");
                err.className = "ext-error";
                err.textContent = e.error;
                row.appendChild(err);
            }
            const actions = document.createElement("div");
            actions.className = "ext-actions";
            const toggle = document.createElement("button");
            toggle.className = "btn";
            toggle.textContent = e.enabled ? "Disable" : "Enable";
            toggle.addEventListener("click", async () => {
                await odr().request("extensions.setEnabled", { id: e.id, enabled: !e.enabled });
                void render();
            });
            actions.appendChild(toggle);
            const remove = document.createElement("button");
            remove.className = "btn danger";
            remove.textContent = "Remove";
            remove.addEventListener("click", async () => {
                await odr().request("extensions.remove", { id: e.id });
                void render();
            });
            actions.appendChild(remove);
            row.appendChild(actions);
            box.appendChild(row);
        }
    }
    document.addEventListener("DOMContentLoaded", () => {
        void render();
        document.getElementById("b-import").addEventListener("click", async () => {
            const input = document.getElementById("i-path");
            const result = document.getElementById("import-result");
            const path = input.value.trim();
            if (!path) {
                result.textContent = "Enter the folder that contains manifest.json.";
                return;
            }
            result.textContent = "Importing...";
            try {
                await odr().request("extensions.import", { path: path });
                result.textContent = "Imported.";
                input.value = "";
                void render();
            }
            catch (err) {
                result.textContent = "Import failed: " + String(err.message || err);
            }
            window.setTimeout(() => { result.textContent = ""; }, 6000);
        });
    });
})(ExtensionsPage || (ExtensionsPage = {}));
