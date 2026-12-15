// ODRYSS - Bridge handler implementation: security gate + JSON envelope.
#include "bridge/bridge_router.h"

#include "app/app_context.h"
#include "bridge/bridge_api.h"
#include "cef/client_handler.h"
#include "util/json.h"
#include "util/log.h"

namespace odr {

namespace {

/// Internal pages live on the embedded UI server (or the legacy odrss
/// scheme, retained for the scheme-handler path).
bool IsInternalFrameUrl(const std::string& url) {
  if (!AppContext::TryInstance()) {
    return url.rfind("odrss://", 0) == 0;
  }
  return AppContext::instance().IsInternalUiUrl(url);
}

}  // namespace

BridgeHandler::BridgeHandler(ClientHandler* owner) : owner_(owner) {}

bool BridgeHandler::OnQuery(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<CefFrame> frame, int64_t query_id,
                            const CefString& request, bool persistent,
                            CefRefPtr<Callback> callback) {
  if (!owner_) {
    callback->Failure(-32000, "bridge unavailable");
    return true;
  }

  // ----- Security gate -----
  std::string frame_url = frame->GetURL().ToString();
  bool allowed = false;
  if (owner_->role() == ClientHandler::Role::kChromeUI) {
    // The chrome surface is trusted; any frame within it is ours.
    allowed = IsInternalFrameUrl(frame_url);
  } else {
    // Content browsers: only the main frame, only internal pages.
    allowed = frame->IsMain() && IsInternalFrameUrl(frame_url);
  }
  if (!allowed) {
    ODRLOG_WARN("bridge: rejected a query from a non-internal frame");
    callback->Failure(-32600, "forbidden");
    return true;
  }

  // ----- Envelope: {"id":n,"method":"ns.method","params":{...}} -----
  auto parsed = json::Value::Parse(request.ToString());
  if (!parsed || !parsed->IsObject()) {
    callback->Failure(-32700, "invalid JSON");
    return true;
  }
  std::string method = parsed->Get("method")->AsString("");
  if (method.empty()) {
    callback->Failure(-32601, "missing method");
    return true;
  }

  auto reply = [callback](bool ok, const std::string& json_result) {
    if (ok) {
      callback->Success(json_result);
    } else {
      callback->Failure(-32001, json_result);
    }
  };

  BridgeApi::Dispatch(owner_->role(), owner_->owner_window(), method,
                      parsed->Get("params"), std::move(reply));
  return true;  // Handled (sync or async; async replies later).
}

void BridgeHandler::OnQueryCanceled(CefRefPtr<CefBrowser> browser,
                                    CefRefPtr<CefFrame> frame,
                                    int64_t query_id) {
  // Pending async work (suggestions) completes on its own and simply fails
  // to deliver; CEF tolerates replies after cancellation.
}

}  // namespace odr
