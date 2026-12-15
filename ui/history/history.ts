/**
 * ODRYSS history page.
 */
namespace HistoryPage {
  const odr = () => (window as unknown as { odryss: Bridge }).odryss;

  interface Bridge {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
    onEvent(fn: (name: string, data: unknown) => void): void;
  }

  interface Entry {
    url: string; title: string; visits: number; lastVisit: number;
  }

  function div(cls: string, text: string): HTMLDivElement {
    const d = document.createElement("div");
    d.className = cls;
    d.textContent = text;  // text only: titles/URLs are website-controlled
    return d;
  }

  function fmtTime(ms: number): string {
    const d = new Date(ms);
    return d.toLocaleDateString() + " " + d.toLocaleTimeString();
  }

  async function render(query: string): Promise<void> {
    const list = document.getElementById("list") as HTMLDivElement;
    const entries = (await odr().request<Entry[]>(
        query ? "history.search" : "history.recent",
        query ? { query: query } : { limit: 500 })) as Entry[];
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
      row.appendChild(div("sub",
          fmtTime(e.lastVisit) + " \u00b7 " + String(e.visits) + " visits"));
      const del = document.createElement("button");
      del.className = "btn";
      del.textContent = "remove";
      del.addEventListener("click", async () => {
        await odr().request("history.remove", { url: e.url });
        void render((document.getElementById("q") as HTMLInputElement).value);
      });
      row.appendChild(del);
      list.appendChild(row);
    }
  }

  document.addEventListener("DOMContentLoaded", () => {
    const q = document.getElementById("q") as HTMLInputElement;
    let timer: number | undefined;
    q.addEventListener("input", () => {
      window.clearTimeout(timer);
      timer = window.setTimeout(() => void render(q.value.trim()), 200);
    });
    document.getElementById("clear-hour")!.addEventListener("click", async () => {
      await odr().request("history.clear", { range: "hour" });
      q.value = "";
      void render("");
    });
    document.getElementById("clear-day")!.addEventListener("click", async () => {
      await odr().request("history.clear", { range: "day" });
      q.value = "";
      void render("");
    });
    document.getElementById("clear-all")!.addEventListener("click", async () => {
      await odr().request("history.clear", { range: "all" });
      q.value = "";
      void render("");
    });
    void render("");
  });
}
