"use strict";
/**
 * ODRYSS UI bridge (compiled to bridge.js by tsc).
 *
 * Browser-side: CefMessageRouter with query function "odryssQuery".
 * Native -> UI events arrive through _onEvent (ExecuteJavaScript).
 */
var OdryssBridge;
(function (OdryssBridge) {
    let queryId = 0;
    const pending = new Map();
    const listeners = [];
    function request(method, params) {
        return new Promise((resolve, reject) => {
            const id = ++queryId;
            pending.set(id, { resolve: resolve, reject });
            const payload = JSON.stringify({ id: id, method: method, params: params ?? {} });
            const query = window["odryssQuery"];
            const accepted = query({
                request: payload,
                persistent: false,
                onSuccess: (response) => {
                    pending.delete(id);
                    // Native replies are JSON strings; parse them for the UI.
                    try {
                        resolve(JSON.parse(response));
                    }
                    catch {
                        resolve(response);
                    }
                },
                onFailure: (code, text) => {
                    pending.delete(id);
                    reject(new Error(text || "bridge error " + code));
                },
            });
            if (!accepted) {
                pending.delete(id);
                reject(new Error("bridge unavailable"));
            }
        });
    }
    OdryssBridge.request = request;
    function onEvent(fn) {
        listeners.push(fn);
    }
    OdryssBridge.onEvent = onEvent;
    /** Called by the browser process via ExecuteJavaScript. */
    function _onEvent(json) {
        try {
            for (const fn of listeners) {
                fn(json.event, json.data);
            }
        }
        catch (e) {
            console.error("event handler error", e);
        }
    }
    OdryssBridge._onEvent = _onEvent;
    function focusOmnibox() {
        const el = document.getElementById("omnibox");
        if (el) {
            el.focus();
            el.select();
        }
    }
    OdryssBridge.focusOmnibox = focusOmnibox;
    /**
     * Opens the find bar and focuses its input. Called from native when Ctrl+F
     * is pressed inside page content (the page itself is focused, so its own
     * keydown handler never sees the shortcut). The chrome page listens for
     * the event because only it owns the find-bar state.
     */
    function focusFind() {
        document.dispatchEvent(new CustomEvent("odryss-find-open"));
        const el = document.getElementById("find-input");
        if (el) {
            el.focus();
            el.select();
        }
    }
    OdryssBridge.focusFind = focusFind;
})(OdryssBridge || (OdryssBridge = {}));
window["odryss"] = OdryssBridge;
