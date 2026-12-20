/**
 * ODRYSS UI bridge (compiled to bridge.js by tsc).
 *
 * Browser-side: CefMessageRouter with query function "odryssQuery".
 * Native -> UI events arrive through _onEvent (ExecuteJavaScript).
 */
namespace OdryssBridge {
  export type EventListener = (name: string, data: unknown) => void;

  let queryId = 0;
  const pending = new Map<number, { resolve: (v: unknown) => void; reject: (e: unknown) => void }>();
  const listeners: EventListener[] = [];

  export function request<T = unknown>(method: string, params?: unknown): Promise<T> {
    return new Promise<T>((resolve, reject) => {
      const id = ++queryId;
      pending.set(id, { resolve: resolve as (v: unknown) => void, reject });
      const payload = JSON.stringify({ id: id, method: method, params: params ?? {} });
      const query = (window as unknown as Record<string, unknown>)["odryssQuery"] as
          ((arg: { request: string; persistent: boolean;
                   onSuccess: (r: string) => void;
                   onFailure: (c: number, t: string) => void }) => number);
      const accepted = query({
        request: payload,
        persistent: false,
        onSuccess: (response: string) => {
          pending.delete(id);
          // Native replies are JSON strings; parse them for the UI.
          try {
            resolve(JSON.parse(response) as unknown as T);
          } catch {
            resolve(response as unknown as T);
          }
        },
        onFailure: (code: number, text: string) => {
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

  export function onEvent(fn: EventListener): void {
    listeners.push(fn);
  }

  /** Called by the browser process via ExecuteJavaScript. */
  export function _onEvent(json: { event: string; data: unknown }): void {
    try {
      for (const fn of listeners) {
        fn(json.event, json.data);
      }
    } catch (e) {
      console.error("event handler error", e);
    }
  }

  export function focusOmnibox(): void {
    const el = document.getElementById("omnibox") as HTMLInputElement | null;
    if (el) {
      el.focus();
      el.select();
    }
  }

  /**
   * Opens the find bar and focuses its input. Called from native when Ctrl+F
   * is pressed inside page content (the page itself is focused, so its own
   * keydown handler never sees the shortcut). The chrome page listens for
   * the event because only it owns the find-bar state.
   */
  export function focusFind(): void {
    document.dispatchEvent(new CustomEvent("odryss-find-open"));
    const el = document.getElementById("find-input") as HTMLInputElement | null;
    if (el) {
      el.focus();
      el.select();
    }
  }
}

(window as unknown as Record<string, unknown>)["odryss"] = OdryssBridge;
