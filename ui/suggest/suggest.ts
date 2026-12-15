/**
 * ODRYSS omnibox suggestion popup (overlay BrowserView page).
 *
 * Native drives rendering: window.Suggest.render(items, selected) and
 * window.Suggest.select(selected) are invoked via ExecuteJavaScript. Item
 * clicks are reported to the owning window's chrome page through the bridge
 * ("chrome.suggestPick"); the chrome page owns the suggestion state and the
 * navigation that follows a pick.
 */
namespace SuggestPopup {
  const odr = () => (window as unknown as { odryss: Bridge }).odryss;

  interface Bridge {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
  }

  function el<T extends HTMLElement>(id: string): T {
    return document.getElementById(id) as T;
  }

  interface MenuRow { id?: string; label?: string; accel?: string; sep?: boolean; }

  /** Main menu rows (native overlay). Clicks report the row id by bridge. */
  function renderMenu(items: MenuRow[]): void {
    const list = el<HTMLDivElement>("menu-list");
    el<HTMLDivElement>("suggest-list").hidden = true;
    list.textContent = "";
    for (const it of items) {
      if (it.sep) {
        const sep = document.createElement("div");
        sep.className = "menu-sep";
        list.appendChild(sep);
        continue;
      }
      const row = document.createElement("div");
      row.className = "menu-item";
      const label = document.createElement("span");
      label.textContent = it.label || "";
      row.appendChild(label);
      if (it.accel) {
        const accel = document.createElement("span");
        accel.className = "accel";
        accel.textContent = it.accel;
        row.appendChild(accel);
      }
      row.addEventListener("mousedown", (e) => {
        e.preventDefault();
        e.stopPropagation();
        odr().request("chrome.menuPick", { id: it.id || "" }).catch(() => {});
      });
      list.appendChild(row);
    }
    list.hidden = false;
  }

  function render(items: string[], selected: number): void {
    el<HTMLDivElement>("menu-list").hidden = true;
    const box = el<HTMLDivElement>("suggest-list");
    box.textContent = "";
    if (!items.length) {
      box.hidden = true;
      return;
    }
    items.forEach((s, i) => {
      const item = document.createElement("div");
      item.className = "suggest-item" + (i === selected ? " sel" : "");
      item.dataset.i = String(i);
      item.textContent = s;
      box.appendChild(item);
    });
    box.hidden = false;
    for (const item of Array.from(box.children) as HTMLElement[]) {
      item.addEventListener("mousedown", (e) => {
        // Report the pick before anything can hide the popup; navigation is
        // performed by the chrome page when it receives suggest.pick.
        e.preventDefault();
        e.stopPropagation();
        odr().request("chrome.suggestPick",
            { index: Number(item.dataset.i || 0) }).catch(() => {});
      });
    }
    const sel = box.querySelector(".suggest-item.sel") as HTMLElement | null;
    if (sel) sel.scrollIntoView({ block: "nearest" });
  }

  function select(selected: number): void {
    const box = el<HTMLDivElement>("suggest-list");
    const items = Array.from(box.children) as HTMLElement[];
    items.forEach((n, i) => n.classList.toggle("sel", i === selected));
    if (items[selected]) items[selected].scrollIntoView({ block: "nearest" });
  }

  document.addEventListener("DOMContentLoaded", () => {
    (window as unknown as Record<string, unknown>)["Suggest"] = { render, select, renderMenu };
    // First-use race: native may have rendered while this page was still
    // loading; ask it to replay the last render.
    odr().request("chrome.suggestReady").catch(() => { /* bridge not ready */ });
  });
}
