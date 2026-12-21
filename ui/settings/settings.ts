/**
 * ODRYSS settings page: loads, edits, and persists settings via the bridge.
 */
namespace SettingsPage {
  const odr = () => (window as unknown as { odryss: Bridge }).odryss;

  interface Bridge {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
    onEvent(fn: (name: string, data: unknown) => void): void;
  }

  interface AllowEntry { host: string; }

  const SELECTS: Array<[string, string]> = [
    ["s-animations", "appearance.animations"],
    ["s-bookmarkbar", "appearance.show_bookmark_bar"],
    ["s-hwaccel", "performance.hardware_accel"],
    ["s-sleep", "performance.tab_sleep_enabled"],
    ["s-sleepmin", "performance.tab_sleep_minutes"],
    ["s-adblock", "privacy.adblock_enabled"],
    ["s-history", "privacy.history_enabled"],
    ["s-retention", "privacy.history_retention_days"],
    ["s-telegram-notifications", "apps.telegram.notifications"],
    ["s-telegram-camera", "apps.telegram.camera"],
    ["s-telegram-microphone", "apps.telegram.microphone"],
    ["s-engine", "search.default_engine"],
    ["s-suggest", "search.suggestions"],
    ["s-askwhere", "downloads.ask_where"],
    ["s-restore", "session.restore"],
    ["s-upchannel", "updates.channel"],
    ["s-upautocheck", "updates.auto_check"],
    ["s-upautodl", "updates.auto_download"],
    ["s-upnotify", "updates.notify"],
  ];

  function esc(s: string): string {
    return s.replace(/[&<>"']/g, (c) => ({
      "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;"
    }[c] as string));
  }

  // ---------------- Updates / About ----------------

  interface UpdaterStatus {
    state: string;
    supported: boolean;
    currentVersion: string;
    channel: string;
    lastCheckMs: number;
    lastSuccessMs: number;
    lastInstalledVersion: string;
    lastInstallMs: number;
    snoozedVersion: string;
    error: string;
    releasesPage: string;
    available: {
      version: string; notes: string; publishedAt: string;
      prerelease: boolean; mandatory: boolean;
    };
    progress: { received: number; total: number; percent: number };
  }

  function mb(n: number): string {
    return (n / 1048576).toFixed(1);
  }

  function ago(ms: number): string {
    if (!ms) return "never";
    const diff = Date.now() - ms;
    if (diff < 60000) return "just now";
    if (diff < 3600000) return Math.floor(diff / 60000) + " min ago";
    if (diff < 86400000) return Math.floor(diff / 3600000) + " h ago";
    return new Date(ms).toLocaleString();
  }

  function button(label: string, cls: string,
                  onClick: () => void): HTMLButtonElement {
    const b = document.createElement("button");
    b.className = "btn " + cls;
    b.textContent = label;
    b.addEventListener("click", onClick);
    return b;
  }

  function renderUpdater(s: UpdaterStatus): void {
    const ver = document.getElementById("about-version")!;
    ver.textContent = "ODRYSS " + s.currentVersion;
    const chan = document.getElementById("about-channel")!;
    chan.textContent = "(" + s.channel + " channel)";
    const last = document.getElementById("about-lastcheck")!;
    last.textContent = s.lastSuccessMs
        ? "Last successful update check: " + ago(s.lastSuccessMs)
        : "Never checked for updates";

    const complete = document.getElementById("about-complete")!;
    if (s.lastInstalledVersion === s.currentVersion && s.lastInstallMs &&
        Date.now() - s.lastInstallMs < 86400000) {
      complete.textContent = "Update complete: you are running ODRYSS " +
          s.currentVersion + ".";
      complete.hidden = false;
    } else {
      complete.hidden = true;
    }

    const panel = document.getElementById("update-panel")!;
    panel.innerHTML = "";
    if (!s.supported) {
      const p = document.createElement("div");
      p.className = "sub";
      p.textContent =
          "Automatic updates are not available on this platform; download " +
          "new versions from the releases page manually.";
      panel.appendChild(p);
      return;
    }

    const line = (text: string, cls?: string): HTMLDivElement => {
      const d = document.createElement("div");
      d.className = cls || "sub";
      d.textContent = text;
      return d;
    };

    switch (s.state) {
      case "checking":
        panel.appendChild(line("Checking GitHub for updates\u2026"));
        break;
      case "upToDate":
        panel.appendChild(line("ODRYSS is up to date.", "up-ok"));
        break;
      case "available": {
        panel.appendChild(line("ODRYSS " + s.available.version +
            " is available (you have " + s.currentVersion + ")" +
            (s.available.prerelease ? " \u00b7 beta build" : ""),
            "up-ok"));
        if (s.available.notes) {
          const notes = document.createElement("div");
          notes.className = "upnotes";
          notes.textContent = s.available.notes;
          panel.appendChild(notes);
        }
        const actions = document.createElement("div");
        actions.className = "about-actions";
        actions.appendChild(button("Download update", "primary",
            () => void odr().request("updater.download")));
        actions.appendChild(button("Remind me later", "",
            () => void odr().request("updater.snooze")));
        panel.appendChild(actions);
        break;
      }
      case "downloading": {
        const outer = document.createElement("div");
        outer.className = "progress-outer";
        const inner = document.createElement("div");
        inner.className = "progress-inner";
        inner.style.width = Math.max(2, s.progress.percent) + "%";
        outer.appendChild(inner);
        panel.appendChild(outer);
        const size = s.progress.total
            ? mb(s.progress.received) + " of " + mb(s.progress.total) + " MB"
            : mb(s.progress.received) + " MB downloaded";
        panel.appendChild(line(size + " (" + s.progress.percent + "%)"));
        const actions = document.createElement("div");
        actions.className = "about-actions";
        actions.appendChild(button("Cancel", "",
            () => void odr().request("updater.cancelDownload")));
        panel.appendChild(actions);
        break;
      }
      case "staged": {
        panel.appendChild(line("ODRYSS " + s.available.version +
            " is downloaded and verified. Install it now?"));
        const actions = document.createElement("div");
        actions.className = "about-actions";
        actions.appendChild(button("Restart and update", "primary",
            () => void odr().request("updater.installNow")));
        actions.appendChild(button("Later", "",
            () => void odr().request("updater.snooze")));
        panel.appendChild(actions);
        break;
      }
      case "installing":
        panel.appendChild(line(
            "Closing ODRYSS and applying the update\u2026 The browser " +
            "restarts automatically when finished."));
        break;
      case "failed":
        panel.appendChild(line("Update check/download failed:", "up-err"));
        panel.appendChild(line(s.error || "unknown error", "up-err"));
        panel.appendChild(button("Try again", "",
            () => void odr().request("updater.checkNow")));
        break;
      default:
        break;
    }
  }

  async function refreshUpdater(): Promise<void> {
    try {
      const status = await odr().request<UpdaterStatus>("updater.status");
      renderUpdater(status);
    } catch { /* bridge not ready yet */ }
  }

  async function load(): Promise<void> {
    const all = await odr().request<Record<string, string>>("settings.getAll");
    for (const [elemId, key] of SELECTS) {
      const sel = document.getElementById(elemId) as HTMLSelectElement;
      if (sel && all[key] !== undefined) sel.value = all[key];
    }
    const dlDir = document.getElementById("s-dldir") as HTMLInputElement;
    dlDir.value = all["downloads.directory"] || "";
    const signalCli = document.getElementById("s-signal-cli") as HTMLInputElement;
    signalCli.value = all["apps.signal.executable"] || "";
    void renderAllowlist();
  }

  function wire(): void {
    for (const [elemId, key] of SELECTS) {
      const sel = document.getElementById(elemId) as HTMLSelectElement;
      sel.addEventListener("change", () => {
        void odr().request("settings.set", { key: key, value: sel.value });
      });
    }
    const dlDir = document.getElementById("s-dldir") as HTMLInputElement;
    dlDir.addEventListener("change", () => {
      void odr().request("settings.set",
          { key: "downloads.directory", value: dlDir.value.trim() });
    });
    const signalCli = document.getElementById("s-signal-cli") as HTMLInputElement;
    signalCli.addEventListener("change", () => {
      void odr().request("settings.set",
          { key: "apps.signal.executable", value: signalCli.value.trim() });
    });
    document.getElementById("b-cleardata")!.addEventListener("click", async () => {
      const result = await odr().request<string>("privacy.clearData",
          { history: true, cookies: true, cache: false });
      document.getElementById("clear-result")!.textContent =
          "Cleared (history, cookies)";
      window.setTimeout(() => {
        document.getElementById("clear-result")!.textContent = "";
      }, 5000);
    });
  }

  async function renderAllowlist(): Promise<void> {
    const status = await odr().request<{ allowlist: string[] }>("privacy.status");
    const box = document.getElementById("allowlist") as HTMLDivElement;
    const hosts = (status.allowlist || []) as string[];
    if (!hosts.length) {
      box.textContent = "(none)";
      return;
    }
    box.textContent = "";
    for (const host of hosts) {
      const row = document.createElement("div");
      const code = document.createElement("code");
      code.textContent = host;
      row.appendChild(code);
      row.appendChild(document.createTextNode(" "));
      const btn = document.createElement("button");
      btn.className = "btn";
      btn.textContent = "remove";
      btn.addEventListener("click", async () => {
        await odr().request("privacy.removeAllow", { host: host });
        void renderAllowlist();
      });
      row.appendChild(btn);
      box.appendChild(row);
    }
  }

  document.addEventListener("DOMContentLoaded", () => {
    void (async () => {
      await load();
      wire();
    })();
    odr().onEvent((name) => {
      if (name === "updater.state") void refreshUpdater();
    });
    void refreshUpdater();
    document.getElementById("b-checkupdates")!.addEventListener("click",
        () => void odr().request("updater.checkNow"));
    document.getElementById("b-releases")!.addEventListener("click",
        async () => {
          const status = await odr().request<UpdaterStatus>("updater.status");
          if (status.releasesPage) {
            void odr().request("tabs.create",
                { url: status.releasesPage, background: true });
          }
        });
  });
}
