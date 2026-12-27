// Headless regression tests for ODRYSS internal pages (compiled ui/**/*.js).
// Each page is loaded into jsdom with a mocked window.odryss bridge, so no
// CEF process is needed. Payloads are harmless markup-shaped strings: the
// assertions prove they end up as text, never as elements/handlers.
import { test } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { JSDOM } from "jsdom";

const UI = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../ui");
const read = (p) => fs.readFileSync(path.join(UI, p), "utf8");

const EVIL = '<img src=x onerror="window.__pwned=1"><script>window.__pwned=1</script>';
const EVIL2 = '"><svg onload="window.__pwned=1">';

/** Loads ui/<page>/index.html body + compiled script, with a mock bridge. */
async function loadPage(page, script, handlers = {}, extra = {}) {
  const html = read(`${page}/index.html`)
    .replace(/<script[^>]*><\/script>/g, "")          // we inject scripts ourselves
    .replace(/<link[^>]*>/g, "");
  const dom = new JSDOM(html, { runScripts: "outside-only", pretendToBeVisual: true,
                                url: `odrss://${page}/` });
  const w = dom.window;
  // Let jsdom fire its own DOMContentLoaded first; the page script is added
  // afterwards and the event dispatched exactly once by us.
  if (w.document.readyState === "loading") {
    await new Promise((r) => w.document.addEventListener("DOMContentLoaded", r, { once: true }));
  }
  w.HTMLElement.prototype.scrollIntoView = function () {};
  const calls = [];
  const listeners = [];
  w.odryss = {
    request: async (method, params) => {
      calls.push({ method, params });
      const h = handlers[method];
      if (typeof h === "function") return h(params);
      if (h !== undefined) return h;
      return {};
    },
    onEvent: (fn) => listeners.push(fn),
    focusOmnibox() {},
  };
  w.__listeners = listeners;
  Object.assign(w, extra);
  w.eval(read(`${page}/${script}`));
  w.document.dispatchEvent(new w.Event("DOMContentLoaded"));
  await new Promise((r) => setTimeout(r, 30));
  return { dom, w, d: w.document, calls, listeners };
}

function assertNoInjection(w, root) {
  assert.equal(w.__pwned, undefined, "payload executed");
  assert.equal(root.querySelectorAll("script, svg, img[src=x]").length, 0);
  for (const el of root.querySelectorAll("*")) {
    for (const a of el.getAttributeNames()) {
      assert.ok(!a.startsWith("on"), `inline handler attribute ${a} on <${el.tagName}>`);
    }
  }
}

// ---------------- Bug 5: start page ----------------
test("start: malicious titles/URLs render as text, not markup", async () => {
  const { w, d, calls } = await loadPage("start", "start.js", {
    "bookmarks.tree": { children: [{ id: 1, type: 0, title: "Bar", url: "", children: [
      { id: 10, type: 1, title: EVIL, url: "https://evil.example/a" },
      { id: 11, type: 1, title: "js", url: "javascript:window.__pwned=1" },
    ] }] },
    "history.top": [
      { url: "https://x.example/'+alert(1)+'", title: EVIL2 },
      { url: "data:text/html,<script>1</script>", title: "data url" },
    ],
    "privacy.status": { blockedToday: 3, hasRules: true },
  });
  const tiles = d.getElementById("tiles");
  const labels = [...tiles.querySelectorAll(".label")].map((n) => n.textContent);
  assert.deepEqual(labels, [EVIL, EVIL2]);          // exact text, unparsed
  assert.equal(tiles.querySelectorAll(".tile").length, 2); // js:/data: skipped
  assertNoInjection(w, tiles);
  // Broken favicon falls back to a plain-text letter (no outerHTML injection).
  const img = tiles.querySelector("img");
  img.dispatchEvent(new w.Event("error"));
  assert.equal(tiles.querySelector(".glyph").textContent, "E");
  assertNoInjection(w, tiles);
  // Click navigates only via nav.omnibox with the safe URL.
  tiles.querySelector(".tile").click();
  assert.ok(calls.some((c) => c.method === "nav.omnibox" && c.params.text === "https://evil.example/a"));
});

// ---------------- Bug 4 + 13 + XSS: bookmarks ----------------
test("bookmarks: text-only rendering, clickable rows, safe open, valid export", async () => {
  const tree = { format: "odryss-bookmarks", version: 1, children: [
    { id: 1, type: 0, title: "Bar", url: "", children: [
      { id: 5, type: 0, title: "Folder " + EVIL, url: "", children: [
        { id: 6, type: 1, title: EVIL, url: "https://ok.example/x?a=1&b=2" } ] },
      { id: 7, type: 1, title: "bad", url: "javascript:window.__pwned=1" } ] } ] };
  let blobText = null;
  const { w, d, calls } = await loadPage("bookmarks", "bookmarks.js", { "bookmarks.tree": tree }, {});
  w.Blob = class { constructor(parts) { blobText = parts.join(""); } };
  w.URL.createObjectURL = () => "blob:mock";
  w.URL.revokeObjectURL = () => {};
  w.HTMLAnchorElement.prototype.click = function () {};
  const root = d.getElementById("tree");
  assertNoInjection(w, root);
  const rows = [...root.querySelectorAll(".list-row")];
  const clickable = rows.filter((r) => r.classList.contains("clickable"));
  assert.equal(clickable.length, 2);                 // two leaf bookmarks, not the folders
  assert.ok(rows.some((r) => !r.classList.contains("clickable"))); // folders inert
  // javascript: bookmark does not reach tabs.create; the https one does.
  clickable.forEach((r) => r.click());
  const created = calls.filter((c) => c.method === "tabs.create").map((c) => c.params.url);
  assert.deepEqual(created, ["https://ok.example/x?a=1&b=2"]);
  // Export serializes the (already parsed) tree object, not "[object Object]".
  d.getElementById("b-export").click();
  await new Promise((r) => setTimeout(r, 20));
  assert.notEqual(blobText, null);
  assert.ok(!blobText.includes("[object Object]"));
  assert.deepEqual(JSON.parse(blobText), tree);
});

// ---------------- Bug 12 + XSS: history ----------------
test("history: text-only rendering and clearing resets the search box", async () => {
  const entries = [{ url: "https://h.example/", title: EVIL, visits: 2, lastVisit: 1700000000000 }];
  const { w, d, calls } = await loadPage("history", "history.js", {
    "history.recent": entries, "history.search": entries });
  const list = d.getElementById("list");
  assert.equal(list.querySelector(".title").textContent, EVIL);
  assertNoInjection(w, list);
  const q = d.getElementById("q");
  for (const id of ["clear-hour", "clear-day", "clear-all"]) {
    q.value = "old query";
    d.getElementById(id).click();
    await new Promise((r) => setTimeout(r, 20));
    assert.equal(q.value, "", `${id} must empty the search field`);
    assert.equal(calls.at(-1).method, "history.recent");
  }
});

// ---------------- Extensions page XSS + styling hooks ----------------
test("extensions: names/errors are text; classes match extensions.css", async () => {
  const { w, d } = await loadPage("extensions", "extensions.js", {
    "extensions.list": [{ id: "a", name: EVIL, version: EVIL2, manifestVersion: 3,
                          enabled: false, error: EVIL, permissions: [] }] });
  const box = d.getElementById("ext-list");
  assert.equal(box.querySelector(".ext-name").textContent, EVIL);
  assert.equal(box.querySelector(".ext-error").textContent, EVIL);
  assertNoInjection(w, box);
  const css = read("extensions/extensions.css");
  for (const c of ["ext-row", "ext-head", "ext-name", "ext-meta", "ext-error", "ext-actions"]) {
    assert.ok(css.includes("." + c), `extensions.css lacks .${c}`);
  }
});

// ---------------- Suggest popup ----------------
test("suggest: bridge loaded first, items are text, ready + pick reach the bridge", async () => {
  const html = read("suggest/index.html");
  assert.ok(html.indexOf("../shared/bridge.js") !== -1, "bridge.js not included");
  assert.ok(html.indexOf("../shared/bridge.js") < html.indexOf("suggest.js"), "bridge must precede suggest.js");
  const { w, d, calls } = await loadPage("suggest", "suggest.js");
  assert.ok(calls.some((c) => c.method === "chrome.suggestReady"));
  w.Suggest.render([EVIL, "plain"], 1);
  const box = d.getElementById("suggest-list");
  assert.equal(box.children[0].textContent, EVIL);
  assert.ok(box.children[1].classList.contains("sel"));
  assertNoInjection(w, box);
  box.children[0].dispatchEvent(new w.MouseEvent("mousedown", { bubbles: true, cancelable: true }));
  assert.equal(JSON.stringify(calls.at(-1)), JSON.stringify({ method: "chrome.suggestPick", params: { index: 0 } }));
});

// ---------------- Static page wiring ----------------
test("error page links its stylesheet; bridge present where scripts need it", () => {
  assert.match(read("error/index.html"), /href="error\.css"/);
  assert.match(read("extensions/index.html"), /href="extensions\.css"/);
  for (const dir of fs.readdirSync(UI)) {
    if (dir === "shared") continue;
    const html = read(`${dir}/index.html`);
    const js = fs.readFileSync(path.join(UI, dir, fs.readdirSync(path.join(UI, dir)).find((f) => f.endsWith(".js")))).toString();
    if (js.includes("odryss")) assert.match(html, /shared\/bridge\.js/, `${dir} uses window.odryss without bridge.js`);
    // Every stylesheet/script referenced must exist.
    for (const m of html.matchAll(/(?:href|src)="([^"#]+\.(?:css|js))"/g)) {
      assert.ok(fs.existsSync(path.join(UI, dir, m[1])), `${dir}: missing ${m[1]}`);
    }
  }
});

// ---------------- Chrome UI ----------------
function chromeHandlers(tabList) {
  return {
    "settings.getAll": { "appearance.show_bookmark_bar": "0" },
    "privacy.status": { blockedToday: 1234 },
    "tabs.list": tabList,
    "updater.status": { state: "idle" },
  };
}

test("chrome: tab titles are text, one active tab, globe fallback, badge on privacy button", async () => {
  const tabList = [
    { id: 1, url: "https://a.example", title: EVIL, state: 0, pinned: true, active: false },
    { id: 2, url: "https://b.example", title: "B", state: 1, pinned: false, active: true },
    { id: 3, url: "https://c.example", title: "C", state: 2, pinned: false, active: false },
  ];
  const { w, d } = await loadPage("chrome", "chrome.js", chromeHandlers(tabList));
  const strip = d.getElementById("tabstrip");
  assertNoInjection(w, strip);
  assert.equal(strip.querySelectorAll(".tab").length, 3);
  assert.equal(strip.querySelectorAll(".tab.active").length, 1);
  assert.equal(strip.querySelector(".tab.active").dataset.id, "2");
  assert.equal(strip.querySelector(".tab .title").textContent, EVIL);
  const icon = strip.querySelector(".favicon");
  assert.ok(icon.getAttribute("src").startsWith("data:image/svg+xml"));
  assert.ok(!read("chrome/chrome.ts").includes("globe.png"));
  // Badge lives on the privacy button, not Downloads, and abbreviates.
  assert.ok(d.querySelector("#btn-privacy #blocked-badge"));
  assert.equal(d.querySelector("#btn-downloads #blocked-badge"), null);
  assert.equal(d.getElementById("blocked-badge").textContent, "1.2k");
});

test("chrome: legacy payload without 'active' never marks several tabs active", async () => {
  const { d } = await loadPage("chrome", "chrome.js", chromeHandlers([
    { id: 1, url: "u1", title: "1", state: 0, pinned: true },
    { id: 2, url: "u2", title: "2", state: 0, pinned: false },
  ]));
  assert.equal(d.querySelectorAll("#tabstrip .tab.active").length, 1);
});

test("chrome: main menu opens in the native overlay, picks run actions, Esc/toggle close it", async () => {
  const { w, d, calls, listeners } = await loadPage("chrome", "chrome.js", chromeHandlers([]));
  const btn = d.getElementById("btn-menu");
  btn.getBoundingClientRect = () => ({ left: 360, right: 390, top: 4, bottom: 34, width: 30, height: 30 });
  assert.equal(d.getElementById("mainmenu"), null, "DOM menu (clipped by the 76px strip) must be gone");
  btn.click();
  const show = calls.find((c) => c.method === "chrome.showMenu");
  assert.ok(show, "chrome.showMenu not requested");
  const p = JSON.parse(JSON.stringify(show.params));
  assert.equal(p.w, 240);
  assert.equal(p.x, 150);                 // right edge aligned with the button
  assert.equal(p.y, 40);
  assert.ok(p.items.some((i) => i.label === "Settings"));
  assert.ok(p.items.every((i) => i.sep || /^m\d+$/.test(i.id)));
  // A pick coming back from native runs that row's action and closes the menu.
  const settings = p.items.find((i) => i.label === "Settings");
  listeners.forEach((fn) => fn("menu.pick", { id: settings.id }));
  await new Promise((r) => setTimeout(r, 10));
  assert.ok(calls.some((c) => c.method === "tabs.create" && c.params.url === "odrss://settings"));
  assert.ok(calls.some((c) => c.method === "chrome.hideMenu"));
  // Signal is an internal page, not an external app launcher.
  btn.click();
  const reopened = calls.filter((c) => c.method === "chrome.showMenu").at(-1);
  const signal = reopened.params.items.find((i) => i.label === "Signal (unofficial)");
  assert.ok(signal, "Signal command missing from menu");
  listeners.forEach((fn) => fn("menu.pick", { id: signal.id }));
  await new Promise((r) => setTimeout(r, 10));
  assert.ok(calls.some((c) => c.method === "tabs.create" && c.params.url === "odrss://signal"));
  // Toggle: second click while open closes it; Escape closes too.
  calls.length = 0;
  btn.click(); btn.click();
  assert.equal(calls.filter((c) => c.method === "chrome.showMenu").length, 1);
  assert.equal(calls.filter((c) => c.method === "chrome.hideMenu").length, 1);
  calls.length = 0;
  btn.click();
  d.dispatchEvent(new w.KeyboardEvent("keydown", { key: "Escape" }));
  assert.equal(calls.filter((c) => c.method === "chrome.hideMenu").length, 1);
  // A forged id is ignored.
  calls.length = 0;
  listeners.forEach((fn) => fn("menu.pick", { id: "evil" }));
  assert.equal(calls.filter((c) => c.method === "tabs.create").length, 0);
});

test("Signal: incoming content is text, pairing stays in memory, and only text RPCs are wired", async () => {
  let qrText = "";
  const intervalCallbacks = [];
  const { w, d, calls } = await loadPage("signal", "signal.js", {
    "signal.status": { available: true, running: true },
    "signal.takeMessages": [
      { sender: EVIL, text: EVIL2, timestamp: 0, hasAttachments: true },
      { sender: "Attachment sender", text: "", timestamp: 0, hasAttachments: true },
    ],
    "signal.call": ({ method }) => method === "startLink"
      ? { deviceLinkUri: "sgnl://linkdevice?uuid=opaque-secret" }
      : {},
  }, {
    setInterval: (fn) => { intervalCallbacks.push(fn); return 1; },
    QRCode: { toCanvas(_canvas, text, _options, done) { qrText = text; done(null); } },
  });

  assert.ok(calls.some((c) => c.method === "signal.status"));
  assert.equal(d.getElementById("service-status").textContent, "Signal service running");
  assert.equal(intervalCallbacks.length, 1);
  intervalCallbacks[0]();
  await new Promise((r) => setTimeout(r, 10));
  const messages = d.getElementById("messages");
  assert.equal(messages.querySelector(".message-meta").textContent, EVIL);
  assert.equal(messages.querySelector("p").textContent, EVIL2);
  assert.equal(messages.querySelectorAll("small").length, 2);
  assert.equal(messages.querySelectorAll(".message")[1].querySelector("p").textContent,
               "Attachment message");
  assertNoInjection(w, messages);

  // Starting the service after page initialization must not create another
  // polling interval.
  d.getElementById("start-service").click();
  await new Promise((r) => setTimeout(r, 10));
  assert.equal(intervalCallbacks.length, 1);

  // The current signal-cli JSON-RPC schema uses recipients/groupIds arrays.
  d.getElementById("recipient").value = "+15551234567";
  d.getElementById("message").value = "Direct test";
  d.getElementById("send").click();
  await new Promise((r) => setTimeout(r, 10));
  const directSend = calls.filter((c) => c.method === "signal.call" && c.params.method === "send").at(-1);
  assert.deepEqual(directSend.params.recipients, ["+15551234567"]);
  assert.equal(directSend.params.message, "Direct test");
  assert.equal("recipient" in directSend.params, false);

  const groupOption = d.createElement("option");
  groupOption.value = "group-id-base64";
  groupOption.textContent = "Test group";
  d.getElementById("group-list").appendChild(groupOption);
  d.getElementById("group-list").value = groupOption.value;
  d.getElementById("message").value = "Group test";
  d.getElementById("send").click();
  await new Promise((r) => setTimeout(r, 10));
  const groupSend = calls.filter((c) => c.method === "signal.call" && c.params.method === "send").at(-1);
  assert.deepEqual(groupSend.params.groupIds, ["group-id-base64"]);
  assert.equal(groupSend.params.message, "Group test");
  assert.equal("groupId" in groupSend.params, false);

  d.getElementById("start-link").click();
  await new Promise((r) => setTimeout(r, 10));
  assert.equal(qrText, "sgnl://linkdevice?uuid=opaque-secret");
  assert.equal(d.getElementById("pairing").hidden, false);
  assert.ok(!d.body.textContent.includes("opaque-secret"), "pairing URI leaked into visible text");
  assert.ok(!d.querySelector("input")?.value.includes("opaque-secret"));
  assert.ok(calls.some((c) => c.method === "signal.call" && c.params.method === "startLink"));

  w.HTMLCanvasElement.prototype.getContext = () => ({ clearRect() {} });
  d.getElementById("finish-link").click();
  await new Promise((r) => setTimeout(r, 10));
  const finish = calls.find((c) => c.method === "signal.call" && c.params.method === "finishLink");
  assert.equal(finish.params.deviceLinkUri, "sgnl://linkdevice?uuid=opaque-secret");
  assert.ok(!read("signal/signal.ts").includes("innerHTML"), "Signal page must not parse server text as HTML");
  w.close();
});

test("suggest overlay: renderMenu paints rows as text and reports picks by id", async () => {
  const { w, d, calls } = await loadPage("suggest", "suggest.js");
  w.Suggest.renderMenu([{ id: "m0", label: EVIL, accel: "Ctrl+T" }, { sep: true }, { id: "m2", label: "Exit" }]);
  const list = d.getElementById("menu-list");
  assert.equal(list.hidden, false);
  assert.equal(list.querySelector(".menu-item span").textContent, EVIL);
  assert.equal(list.querySelectorAll(".menu-sep").length, 1);
  assertNoInjection(w, list);
  list.querySelectorAll(".menu-item")[1].dispatchEvent(new w.MouseEvent("mousedown", { bubbles: true, cancelable: true }));
  assert.equal(JSON.stringify(calls.at(-1)), JSON.stringify({ method: "chrome.menuPick", params: { id: "m2" } }));
  w.Suggest.render(["a"], 0);
  assert.equal(list.hidden, true);
});
