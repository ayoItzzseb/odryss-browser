// ODRYSS - CefRequestHandler implementation: network request filtering,
// privacy decisions, and bridge router lifecycle hooks.
#ifndef ODRYSS_CEF_REQUEST_HANDLER_H_
#define ODRYSS_CEF_REQUEST_HANDLER_H_

#include "include/cef_request_handler.h"
#include "include/cef_ssl_info.h"

namespace odr {

class ClientHandler;

class OdryssRequestHandler : public CefRequestHandler,
                             public CefResourceRequestHandler {
 public:
  explicit OdryssRequestHandler(ClientHandler* owner);

  // CefRequestHandler
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request, bool is_navigation, bool is_download,
      const CefString& request_initiator,
      bool& disable_default_handling) override;
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request, bool user_gesture,
                      bool is_redirect) override;
  void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                 TerminationStatus status,
                                 int error_code,
                                 const CefString& error_string) override;
  bool GetAuthCredentials(CefRefPtr<CefBrowser> browser,
                          const CefString& origin_url, bool is_proxy,
                          const CefString& host, int port,
                          const CefString& realm, const CefString& scheme,
                          CefRefPtr<CefAuthCallback> callback) override;
  bool OnCertificateError(CefRefPtr<CefBrowser> browser,
                          cef_errorcode_t cert_error,
                          const CefString& request_url,
                          CefRefPtr<CefSSLInfo> ssl_info,
                          CefRefPtr<CefCallback> callback) override;

  // CefResourceRequestHandler
  cef_return_value_t OnBeforeResourceLoad(
      CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request,
      CefRefPtr<CefCallback> callback) override;

 private:
  ClientHandler* owner_;
  IMPLEMENT_REFCOUNTING(OdryssRequestHandler);
};

}  // namespace odr

#endif  // ODRYSS_CEF_REQUEST_HANDLER_H_
