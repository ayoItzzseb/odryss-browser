// ODRYSS - Browser-side bridge handler (CefMessageRouterBrowserSide).
//
// SECURITY: OnQuery only accepts requests from
//   - the chrome UI browser (odrss://chrome/, always internal), or
//   - the MAIN frame of a content browser when that frame's URL uses the
//     internal odrss:// scheme (start page, settings, history, ...).
// Web pages therefore cannot reach the bridge, and internal pages cannot
// load inside remote documents (X-Frame-Options + main-frame rule).
#ifndef ODRYSS_BRIDGE_BRIDGE_ROUTER_H_
#define ODRYSS_BRIDGE_BRIDGE_ROUTER_H_

#include "include/wrapper/cef_message_router.h"

namespace odr {

class ClientHandler;

class BridgeHandler : public CefMessageRouterBrowserSide::Handler {
 public:
  explicit BridgeHandler(ClientHandler* owner);

  bool OnQuery(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
               int64_t query_id, const CefString& request, bool persistent,
               CefRefPtr<Callback> callback) override;
  void OnQueryCanceled(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                       int64_t query_id) override;

 private:
  ClientHandler* owner_;
};

}  // namespace odr

#endif  // ODRYSS_BRIDGE_BRIDGE_ROUTER_H_
