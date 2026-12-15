// ODRYSS - Internal "odrss://" scheme: serves the browser UI pages.
//
// Security model:
//   - The scheme is registered as standard + secure in ALL processes.
//   - The factory serves only whitelisted page names from <exe>/ui/<page>/.
//   - Path traversal is rejected; unknown pages return 404.
//   - Every response sets X-Frame-Options: DENY and CSP so remote content
//     cannot embed or script internal pages.
#ifndef ODRYSS_CEF_ODR_SCHEME_H_
#define ODRYSS_CEF_ODR_SCHEME_H_

#include "include/cef_scheme.h"

namespace odr {

/// Registers the factory for odrss:// (browser process, after CefInitialize).
void RegisterOdryssScheme();

class OdryssSchemeFactory : public CefSchemeHandlerFactory {
 public:
  static CefRefPtr<OdryssSchemeFactory> Create();

  CefRefPtr<CefResourceHandler> Create(
      CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
      const CefString& scheme_name,
      CefRefPtr<CefRequest> request) override;

 private:
  IMPLEMENT_REFCOUNTING(OdryssSchemeFactory);
};

}  // namespace odr

#endif  // ODRYSS_CEF_ODR_SCHEME_H_
