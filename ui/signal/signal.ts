/// <reference path="../shared/bridge.ts" />
namespace SignalPage {
  interface QrApi {
    toCanvas(canvas: HTMLCanvasElement, text: string,
             options: { width: number; margin: number; color: { dark: string; light: string } },
             callback: (error: Error | null) => void): void;
  }
  interface Contact {
    name?: string; number?: string; uuid?: string; givenName?: string; familyName?: string;
    profile?: { givenName?: string; familyName?: string };
  }
  interface Group { id?: string; groupId?: string; name?: string; isMember?: boolean; }
  interface Account { number?: string | null; aci?: string; uuid?: string; }
  interface Incoming { sender?: string; text?: string; timestamp?: number; hasAttachments?: boolean; }

  interface BridgeApi {
    request<T = unknown>(method: string, params?: unknown): Promise<T>;
  }
  const bridge = () => (window as unknown as { odryss: BridgeApi }).odryss;
  const qr = () => (window as unknown as { QRCode: QrApi }).QRCode;
  const byId = <T extends HTMLElement>(id: string): T =>
      document.getElementById(id) as T;

  let pairingUri = "";
  let polling = false;
  let pollTimer: number | null = null;

  function setError(message: string): void {
    byId<HTMLParagraphElement>("error").textContent = message;
  }

  function accountId(): string {
    return byId<HTMLSelectElement>("accounts").value;
  }

  function requestParams(extra: Record<string, unknown> = {}): Record<string, unknown> {
    const account = accountId();
    return account ? { ...extra, account } : extra;
  }

  async function rpc(method: string, params: Record<string, unknown> = {}): Promise<unknown> {
    return bridge().request("signal.call", { method, ...params });
  }

  async function refreshStatus(): Promise<void> {
    try {
      const s = await bridge().request<{ available: boolean; running: boolean }>("signal.status");
      const label = !s.available ? "signal-cli not found" :
          (s.running ? "Signal service running" : "Ready to start");
      byId<HTMLSpanElement>("service-status").textContent = label;
      byId<HTMLButtonElement>("start-link").disabled = !s.running;
      byId<HTMLButtonElement>("refresh-accounts").disabled = !s.running;
      byId<HTMLButtonElement>("load-contacts").disabled = !s.running;
      byId<HTMLButtonElement>("load-groups").disabled = !s.running;
    } catch {
      byId<HTMLSpanElement>("service-status").textContent = "Signal unavailable";
    }
  }

  function fillAccounts(value: unknown): void {
    const select = byId<HTMLSelectElement>("accounts");
    const previous = select.value;
    select.textContent = "";
    const list = Array.isArray(value) ? value as Account[] : [];
    for (const account of list) {
      const id = String(account.number || account.aci || account.uuid || "");
      if (!id) continue;
      const option = document.createElement("option");
      option.value = id;
      option.textContent = String(account.number || account.aci || account.uuid || "Signal account");
      select.appendChild(option);
    }
    if (!select.options.length) {
      const option = document.createElement("option");
      option.value = "";
      option.textContent = "No linked accounts — link this browser";
      select.appendChild(option);
    } else if (Array.from(select.options).some((o) => o.value === previous)) {
      select.value = previous;
    }
  }

  async function loadAccounts(): Promise<void> {
    try {
      const accounts = await rpc("listAccounts");
      fillAccounts(accounts);
      setError("");
    } catch (error) {
      setError("Could not load Signal accounts. Start the service and try again.");
    }
  }

  async function startService(): Promise<void> {
    setError("");
    try {
      await bridge().request("signal.start");
      await refreshStatus();
      await loadAccounts();
      beginPolling();
    } catch (error) {
      setError("signal-cli could not be started. Install it or set its executable path in ODRYSS Settings.");
      await refreshStatus();
    }
  }

  async function startLink(): Promise<void> {
    setError("");
    try {
      const response = await rpc("startLink");
      const result = response as { deviceLinkUri?: string };
      const uri = result && typeof result.deviceLinkUri === "string"
          ? result.deviceLinkUri : "";
      if (!uri.startsWith("sgnl://linkdevice?")) {
        setError("signal-cli did not return a device-link URI.");
        return;
      }
      pairingUri = uri; // Memory only; never rendered into the page or logged.
      const box = byId<HTMLDivElement>("pairing");
      box.hidden = false;
      byId<HTMLButtonElement>("finish-link").disabled = false;
      byId<HTMLButtonElement>("copy-link").hidden = false;
      await new Promise<void>((resolve, reject) => {
        qr().toCanvas(byId<HTMLCanvasElement>("pairing-qr"), pairingUri,
            { width: 240, margin: 2, color: { dark: "#12131a", light: "#ffffff" } },
            (error) => error ? reject(error) : resolve());
      });
      setError("");
    } catch (error) {
      setError("Could not start Signal linking. Check the signal-cli installation and try again.");
    }
  }

  async function finishLink(): Promise<void> {
    if (!pairingUri) return;
    byId<HTMLButtonElement>("finish-link").disabled = true;
    byId<HTMLSpanElement>("message-status").textContent =
        "Waiting for approval from your primary Signal device…";
    try {
      await rpc("finishLink", { deviceLinkUri: pairingUri });
      pairingUri = "";
      byId<HTMLDivElement>("pairing").hidden = true;
      byId<HTMLButtonElement>("copy-link").hidden = true;
      byId<HTMLCanvasElement>("pairing-qr").getContext("2d")?.clearRect(0, 0, 260, 260);
      byId<HTMLSpanElement>("message-status").textContent = "Device linked.";
      await loadAccounts();
    } catch (error) {
      byId<HTMLButtonElement>("finish-link").disabled = false;
      byId<HTMLSpanElement>("message-status").textContent = "Linking failed or timed out.";
      setError("Signal device linking did not complete. The QR code may have expired; generate a new one.");
    }
  }

  async function loadContacts(): Promise<void> {
    try {
      const result = await rpc("listContacts", requestParams());
      const list = byId<HTMLSelectElement>("contact-list");
      list.textContent = "";
      const placeholder = document.createElement("option");
      placeholder.value = "";
      placeholder.textContent = "Choose a contact";
      list.appendChild(placeholder);
      for (const contact of (Array.isArray(result) ? result as Contact[] : [])) {
        const id = String(contact.number || contact.uuid || "");
        if (!id) continue;
        const option = document.createElement("option");
        option.value = id;
        const profileName = [contact.profile?.givenName || contact.givenName,
          contact.profile?.familyName || contact.familyName].filter(Boolean).join(" ");
        option.textContent = String(contact.name || profileName || id);
        list.appendChild(option);
      }
      setError("");
    } catch {
      setError("Could not load contacts for the selected account.");
    }
  }

  async function loadGroups(): Promise<void> {
    try {
      const result = await rpc("listGroups", requestParams());
      const list = byId<HTMLSelectElement>("group-list");
      list.textContent = "";
      const placeholder = document.createElement("option");
      placeholder.value = "";
      placeholder.textContent = "No group selected";
      list.appendChild(placeholder);
      for (const group of (Array.isArray(result) ? result as Group[] : [])) {
        if (group.isMember === false) continue;
        const id = String(group.id || group.groupId || "");
        if (!id) continue;
        const option = document.createElement("option");
        option.value = id;
        option.textContent = String(group.name || "Signal group");
        list.appendChild(option);
      }
      setError("");
    } catch {
      setError("Could not load groups for the selected account.");
    }
  }

  function addMessage(sender: string, text: string, timestamp: number,
                      attachment: boolean, outgoing: boolean): void {
    const root = byId<HTMLDivElement>("messages");
    const row = document.createElement("article");
    row.className = "message" + (outgoing ? " outgoing" : "");
    const meta = document.createElement("div");
    meta.className = "message-meta";
    meta.textContent = sender + (timestamp ? " · " + new Date(timestamp).toLocaleString() : "");
    const body = document.createElement("p");
    body.textContent = text || (attachment ? "Attachment message" : "");
    row.append(meta, body);
    if (attachment) {
      const note = document.createElement("small");
      note.textContent = "This message also includes attachments; ODRYSS does not display or download them yet.";
      row.appendChild(note);
    }
    root.appendChild(row);
    while (root.children.length > 300) root.removeChild(root.firstElementChild!);
    root.scrollTop = root.scrollHeight;
  }

  async function receiveMessages(): Promise<void> {
    if (polling) return;
    polling = true;
    try {
      const incoming = await bridge().request<Incoming[]>("signal.takeMessages", { limit: 100 });
      for (const item of (incoming || [])) {
        addMessage(String(item.sender || "Signal contact"), String(item.text || ""),
            Number(item.timestamp) || 0, !!item.hasAttachments, false);
      }
    } catch { /* service may be stopped */ }
    polling = false;
  }

  function beginPolling(): void {
    // DOM startup and Start Signal can both request polling. Keep exactly one
    // timer so repeated service starts do not accumulate background intervals.
    if (pollTimer !== null) return;
    pollTimer = window.setInterval(() => { void receiveMessages(); }, 900);
  }

  async function sendMessage(): Promise<void> {
    const textBox = byId<HTMLTextAreaElement>("message");
    const message = textBox.value.trim();
    const groupId = byId<HTMLSelectElement>("group-list").value;
    const recipient = byId<HTMLInputElement>("recipient").value.trim();
    if (!message) return;
    if (!groupId && !recipient) {
      setError("Choose a contact or enter a recipient, or select a group.");
      return;
    }
    const send = byId<HTMLButtonElement>("send");
    send.disabled = true;
    setError("");
    byId<HTMLSpanElement>("message-status").textContent = "Sending…";
    try {
      // signal-cli's current JSON-RPC API expects plural recipient fields.
      const params = requestParams(groupId
          ? { groupIds: [groupId], message }
          : { recipients: [recipient], message });
      await rpc("send", params);
      addMessage("You", message, Date.now(), false, true);
      textBox.value = "";
      byId<HTMLSpanElement>("message-status").textContent = "Sent.";
    } catch (error) {
      byId<HTMLSpanElement>("message-status").textContent = "";
      setError("Message was not sent. Check the selected account and recipient.");
    } finally {
      send.disabled = false;
    }
  }

  function wire(): void {
    byId<HTMLButtonElement>("start-service").addEventListener("click", () => void startService());
    byId<HTMLButtonElement>("stop-service").addEventListener("click", async () => {
      await bridge().request("signal.stop").catch(() => {});
      byId<HTMLSpanElement>("service-status").textContent = "Stopped";
      byId<HTMLSpanElement>("message-status").textContent = "";
      setError("");
      await refreshStatus();
    });
    byId<HTMLButtonElement>("refresh-accounts").addEventListener("click", () => void loadAccounts());
    byId<HTMLButtonElement>("start-link").addEventListener("click", () => void startLink());
    byId<HTMLButtonElement>("finish-link").addEventListener("click", () => void finishLink());
    byId<HTMLButtonElement>("load-contacts").addEventListener("click", () => void loadContacts());
    byId<HTMLButtonElement>("load-groups").addEventListener("click", () => void loadGroups());
    byId<HTMLButtonElement>("send").addEventListener("click", () => void sendMessage());
    byId<HTMLSelectElement>("contact-list").addEventListener("change", (event) => {
      const value = (event.target as HTMLSelectElement).value;
      if (value) {
        byId<HTMLInputElement>("recipient").value = value;
        byId<HTMLSelectElement>("group-list").value = "";
      }
    });
    byId<HTMLSelectElement>("group-list").addEventListener("change", () => {
      if (byId<HTMLSelectElement>("group-list").value)
        byId<HTMLInputElement>("recipient").value = "";
    });
    byId<HTMLSelectElement>("accounts").addEventListener("change", () => {
      byId<HTMLSelectElement>("contact-list").textContent = "";
      byId<HTMLSelectElement>("group-list").textContent = "";
    });
    byId<HTMLButtonElement>("copy-link").addEventListener("click", async () => {
      if (!pairingUri) return;
      try {
        await navigator.clipboard.writeText(pairingUri);
        byId<HTMLSpanElement>("message-status").textContent = "Pairing link copied to clipboard.";
      } catch {
        setError("Clipboard access is unavailable. Scan the QR code instead.");
      }
    });
  }

  document.addEventListener("DOMContentLoaded", () => {
    wire();
    void refreshStatus();
    beginPolling();
  });
}
