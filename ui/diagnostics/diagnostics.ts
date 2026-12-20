/**
 * ODRYSS diagnostics page: real measured values only.
 */
namespace DiagnosticsPage {
  const odr = () => (window as unknown as { odryss: Bridge }).odryss;

  interface Bridge {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
    onEvent(fn: (name: string, data: unknown) => void): void;
  }

  interface CrashInfo {
    found: boolean; time: string; kind: string; code: string;
    address: string; dumpPath: string;
  }

  interface DiagInfo {
    appVersion: string; cefVersion: string; chromeVersion: string;
    startupProcessMs: number; startupCefMs: number;
    startupWindowMs: number; startupChromeUiMs: number;
    openWindows: number;
    processes: Array<{ pid: number; type: string; memoryKb: number }>;
    totalMemoryKb: number;
    lastCrash?: CrashInfo;
    previousRunCrashed?: boolean;
  }

  interface PrivacyStatus {
    enabled: boolean; blockedToday: number; hasRules: boolean;
    filterStats: {
      lines: number; networkRules: number; exceptions: number;
      cosmetic: number; unsupported: number;
    };
  }

  function esc(s: string): string {
    return s.replace(/[&<>"']/g, (c) => ({
      "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;"
    }[c] as string));
  }

  function row(k: string, v: string): string {
    return "<div><b>" + esc(k) + ":</b> " + esc(v) + "</div>";
  }

  async function render(): Promise<void> {
    const info = await odr().request<DiagInfo>("diagnostics.info");
    const privacy = await odr().request<PrivacyStatus>("privacy.status");

    document.getElementById("versions")!.innerHTML =
        row("ODRYSS", info.appVersion) +
        row("CEF", info.cefVersion) +
        row("Chromium", info.chromeVersion) +
        row("User agent", navigator.userAgent) +
        row("Open windows", String(info.openWindows));

    const t = info;
    document.getElementById("timings")!.innerHTML =
        row("CEF initialize", String(Math.max(0, t.startupCefMs - t.startupProcessMs)) + " ms") +
        row("First window", String(Math.max(0, t.startupWindowMs - t.startupProcessMs)) + " ms") +
        (t.startupChromeUiMs > 0
            ? row("Chrome UI painted",
                  String(t.startupChromeUiMs - t.startupProcessMs) + " ms")
            : "") +
        row("(raw epoch ms logged to logs/odryss.log)", "");

    const procs = info.processes || [];
    let procHtml = "";
    for (const p of procs) {
      procHtml += row(p.type + " (pid " + p.pid + ")",
                      (p.memoryKb / 1024).toFixed(1) + " MB");
    }
    procHtml += row("Total", (info.totalMemoryKb / 1024).toFixed(1) + " MB");
    document.getElementById("procs")!.innerHTML = procHtml;

    const crash = info.lastCrash;
    let crashHtml =
        row("This run", info.previousRunCrashed
            ? "recovered after an unclean shutdown (session restored)"
            : "started cleanly");
    if (crash && crash.found) {
      crashHtml +=
          row("Last crash", crash.time || "unknown") +
          row("Kind", crash.kind || "unknown") +
          row("Code", crash.code || "unknown") +
          row("Address", crash.address || "unknown") +
          row("Minidump", crash.dumpPath || "not written") +
          row("Record", "logs/crash-pending.txt");
    } else {
      crashHtml += row("Last crash", "none recorded");
    }
    document.getElementById("crash")!.innerHTML = crashHtml;

    const fs = privacy.filterStats;
    document.getElementById("privacy")!.innerHTML =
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
    document.getElementById("b-refresh")!.addEventListener("click", () => {
      void render();
    });
    document.getElementById("link-gpu")!.addEventListener("click", (e) => {
      e.preventDefault();
      void odr().request("tabs.create", { url: "chrome://gpu" });
    });
    void render();
    window.setInterval(() => { void render(); }, 5000);
  });
}
