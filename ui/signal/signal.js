"use strict";
/// <reference path="../shared/bridge.ts" />
var SignalPage;
(function (SignalPage) {
    const bridge = () => window.odryss;
    const qr = () => window.QRCode;
    const byId = (id) => document.getElementById(id);
    let pairingUri = "";
    let polling = false;
    let pollTimer = null;
    function setError(message) {
        byId("error").textContent = message;
    }
    function accountId() {
        return byId("accounts").value;
    }
    function requestParams(extra = {}) {
        const account = accountId();
        return account ? { ...extra, account } : extra;
    }
    async function rpc(method, params = {}) {
        return bridge().request("signal.call", { method, ...params });
    }
    async function refreshStatus() {
        try {
            const s = await bridge().request("signal.status");
            const label = !s.available ? "signal-cli not found" :
                (s.running ? "Signal service running" : "Ready to start");
            byId("service-status").textContent = label;
            byId("start-link").disabled = !s.running;
            byId("refresh-accounts").disabled = !s.running;
            byId("load-contacts").disabled = !s.running;
            byId("load-groups").disabled = !s.running;
        }
        catch {
            byId("service-status").textContent = "Signal unavailable";
        }
    }
    function fillAccounts(value) {
        const select = byId("accounts");
        const previous = select.value;
        select.textContent = "";
        const list = Array.isArray(value) ? value : [];
        for (const account of list) {
            const id = String(account.number || account.aci || account.uuid || "");
            if (!id)
                continue;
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
        }
        else if (Array.from(select.options).some((o) => o.value === previous)) {
            select.value = previous;
        }
    }
    async function loadAccounts() {
        try {
            const accounts = await rpc("listAccounts");
            fillAccounts(accounts);
            setError("");
        }
        catch (error) {
            setError("Could not load Signal accounts. Start the service and try again.");
        }
    }
    async function startService() {
        setError("");
        try {
            await bridge().request("signal.start");
            await refreshStatus();
            await loadAccounts();
            beginPolling();
        }
        catch (error) {
            setError("signal-cli could not be started. Install it or set its executable path in ODRYSS Settings.");
            await refreshStatus();
        }
    }
    async function startLink() {
        setError("");
        try {
            const response = await rpc("startLink");
            const result = response;
            const uri = result && typeof result.deviceLinkUri === "string"
                ? result.deviceLinkUri : "";
            if (!uri.startsWith("sgnl://linkdevice?")) {
                setError("signal-cli did not return a device-link URI.");
                return;
            }
            pairingUri = uri; // Memory only; never rendered into the page or logged.
            const box = byId("pairing");
            box.hidden = false;
            byId("finish-link").disabled = false;
            byId("copy-link").hidden = false;
            await new Promise((resolve, reject) => {
                qr().toCanvas(byId("pairing-qr"), pairingUri, { width: 240, margin: 2, color: { dark: "#12131a", light: "#ffffff" } }, (error) => error ? reject(error) : resolve());
            });
            setError("");
        }
        catch (error) {
            setError("Could not start Signal linking. Check the signal-cli installation and try again.");
        }
    }
    async function finishLink() {
        if (!pairingUri)
            return;
        byId("finish-link").disabled = true;
        byId("message-status").textContent =
            "Waiting for approval from your primary Signal device…";
        try {
            await rpc("finishLink", { deviceLinkUri: pairingUri });
            pairingUri = "";
            byId("pairing").hidden = true;
            byId("copy-link").hidden = true;
            byId("pairing-qr").getContext("2d")?.clearRect(0, 0, 260, 260);
            byId("message-status").textContent = "Device linked.";
            await loadAccounts();
        }
        catch (error) {
            byId("finish-link").disabled = false;
            byId("message-status").textContent = "Linking failed or timed out.";
            setError("Signal device linking did not complete. The QR code may have expired; generate a new one.");
        }
    }
    async function loadContacts() {
        try {
            const result = await rpc("listContacts", requestParams());
            const list = byId("contact-list");
            list.textContent = "";
            const placeholder = document.createElement("option");
            placeholder.value = "";
            placeholder.textContent = "Choose a contact";
            list.appendChild(placeholder);
            for (const contact of (Array.isArray(result) ? result : [])) {
                const id = String(contact.number || contact.uuid || "");
                if (!id)
                    continue;
                const option = document.createElement("option");
                option.value = id;
                const profileName = [contact.profile?.givenName || contact.givenName,
                    contact.profile?.familyName || contact.familyName].filter(Boolean).join(" ");
                option.textContent = String(contact.name || profileName || id);
                list.appendChild(option);
            }
            setError("");
        }
        catch {
            setError("Could not load contacts for the selected account.");
        }
    }
    async function loadGroups() {
        try {
            const result = await rpc("listGroups", requestParams());
            const list = byId("group-list");
            list.textContent = "";
            const placeholder = document.createElement("option");
            placeholder.value = "";
            placeholder.textContent = "No group selected";
            list.appendChild(placeholder);
            for (const group of (Array.isArray(result) ? result : [])) {
                if (group.isMember === false)
                    continue;
                const id = String(group.id || group.groupId || "");
                if (!id)
                    continue;
                const option = document.createElement("option");
                option.value = id;
                option.textContent = String(group.name || "Signal group");
                list.appendChild(option);
            }
            setError("");
        }
        catch {
            setError("Could not load groups for the selected account.");
        }
    }
    function addMessage(sender, text, timestamp, attachment, outgoing) {
        const root = byId("messages");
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
        while (root.children.length > 300)
            root.removeChild(root.firstElementChild);
        root.scrollTop = root.scrollHeight;
    }
    async function receiveMessages() {
        if (polling)
            return;
        polling = true;
        try {
            const incoming = await bridge().request("signal.takeMessages", { limit: 100 });
            for (const item of (incoming || [])) {
                addMessage(String(item.sender || "Signal contact"), String(item.text || ""), Number(item.timestamp) || 0, !!item.hasAttachments, false);
            }
        }
        catch { /* service may be stopped */ }
        polling = false;
    }
    function beginPolling() {
        // DOM startup and Start Signal can both request polling. Keep exactly one
        // timer so repeated service starts do not accumulate background intervals.
        if (pollTimer !== null)
            return;
        pollTimer = window.setInterval(() => { void receiveMessages(); }, 900);
    }
    async function sendMessage() {
        const textBox = byId("message");
        const message = textBox.value.trim();
        const groupId = byId("group-list").value;
        const recipient = byId("recipient").value.trim();
        if (!message)
            return;
        if (!groupId && !recipient) {
            setError("Choose a contact or enter a recipient, or select a group.");
            return;
        }
        const send = byId("send");
        send.disabled = true;
        setError("");
        byId("message-status").textContent = "Sending…";
        try {
            // signal-cli's current JSON-RPC API expects plural recipient fields.
            const params = requestParams(groupId
                ? { groupIds: [groupId], message }
                : { recipients: [recipient], message });
            await rpc("send", params);
            addMessage("You", message, Date.now(), false, true);
            textBox.value = "";
            byId("message-status").textContent = "Sent.";
        }
        catch (error) {
            byId("message-status").textContent = "";
            setError("Message was not sent. Check the selected account and recipient.");
        }
        finally {
            send.disabled = false;
        }
    }
    function wire() {
        byId("start-service").addEventListener("click", () => void startService());
        byId("stop-service").addEventListener("click", async () => {
            await bridge().request("signal.stop").catch(() => { });
            byId("service-status").textContent = "Stopped";
            byId("message-status").textContent = "";
            setError("");
            await refreshStatus();
        });
        byId("refresh-accounts").addEventListener("click", () => void loadAccounts());
        byId("start-link").addEventListener("click", () => void startLink());
        byId("finish-link").addEventListener("click", () => void finishLink());
        byId("load-contacts").addEventListener("click", () => void loadContacts());
        byId("load-groups").addEventListener("click", () => void loadGroups());
        byId("send").addEventListener("click", () => void sendMessage());
        byId("contact-list").addEventListener("change", (event) => {
            const value = event.target.value;
            if (value) {
                byId("recipient").value = value;
                byId("group-list").value = "";
            }
        });
        byId("group-list").addEventListener("change", () => {
            if (byId("group-list").value)
                byId("recipient").value = "";
        });
        byId("accounts").addEventListener("change", () => {
            byId("contact-list").textContent = "";
            byId("group-list").textContent = "";
        });
        byId("copy-link").addEventListener("click", async () => {
            if (!pairingUri)
                return;
            try {
                await navigator.clipboard.writeText(pairingUri);
                byId("message-status").textContent = "Pairing link copied to clipboard.";
            }
            catch {
                setError("Clipboard access is unavailable. Scan the QR code instead.");
            }
        });
    }
    document.addEventListener("DOMContentLoaded", () => {
        wire();
        void refreshStatus();
        beginPolling();
    });
})(SignalPage || (SignalPage = {}));
