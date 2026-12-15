"use strict";
/**
 * ODRYSS diagnostics page: real measured values only.
 */
var DiagnosticsPage;
(function (DiagnosticsPage) {
    const odr = () => window.odryss;
    function esc(s) {
        return s.replace(/[&<>"']/g, (c) => ({
            "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;"
        }[c]));
    }
    function row(k, v) {
        return "<div><b>" + esc(k) + ":</b> " + esc(v) + "</div>";
    }
    async function render() {
        const info = await odr().request("diagnostics.info");
        const privacy = await odr().request("privacy.status");
        document.getElementById("versions").innerHTML =
            row("ODRYSS", info.appVersion) +
                row("CEF", info.cefVersion) +
                row("Chromium", info.chromeVersion) +
                row("User agent", navigator.userAgent) +
                row("Open windows", String(info.openWindows));
        const t = info;
        document.getElementById("timings").innerHTML =
            row("CEF initialize", String(Math.max(0, t.startupCefMs - t.startupProcessMs)) + " ms") +
                row("First window", String(Math.max(0, t.startupWindowMs - t.startupProcessMs)) + " ms") +
                (t.startupChromeUiMs > 0
                    ? row("Chrome UI painted", String(t.startupChromeUiMs - t.startupProcessMs) + " ms")
                    : "") +
                row("(raw epoch ms logged to logs/odryss.log)", "");
        const procs = info.processes || [];
        let procHtml = "";
        for (const p of procs) {
            procHtml += row(p.type + " (pid " + p.pid + ")", (p.memoryKb / 1024).toFixed(1) + " MB");
        }
        procHtml += row("Total", (info.totalMemoryKb / 1024).toFixed(1) + " MB");
        document.getElementById("procs").innerHTML = procHtml;
        const fs = privacy.filterStats;
        document.getElementById("privacy").innerHTML =
            row("Blocking", privacy.enabled ? "enabled" : "disabled") +
                row("Rules loaded", privacy.hasRules ? "yes" : "no") +
                row("Blocked today", String(privacy.blockedToday)) +
                row("Filter lines", String(fs.lines)) +
                row("Network rules", String(fs.networkRules)) +
                row("Exceptions", String(fs.exceptions)) +
                row("Cosmetic rules parsed (not applied)", String(fs.cosmetic)) +
                row("Unsupported rules skipped", String(fs.unsupported));
    }
    document.addEventListener("DOMContentLoaded", () => {
        document.getElementById("b-refresh").addEventListener("click", () => {
            void render();
        });
        document.getElementById("link-gpu").addEventListener("click", (e) => {
            e.preventDefault();
            void odr().request("tabs.create", { url: "chrome://gpu" });
        });
        void render();
        window.setInterval(() => { void render(); }, 5000);
    });
})(DiagnosticsPage || (DiagnosticsPage = {}));
