// ODRYSS - CefApp implementation: browser + render process behaviors,
// command-line tuning, custom scheme registration.
#ifndef ODRYSS_APP_ODR_APP_H_
#define ODRYSS_APP_ODR_APP_H_

#include "include/cef_app.h"
#include "include/wrapper/cef_message_router.h"

namespace odr {

class OdryssApp : public CefApp,
                  public CefBrowserProcessHandler,
                  public CefRenderProcessHandler {
 public:
  OdryssApp();

  // ----- CefApp -----
  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }
  CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override {
    return this;
  }
  void OnBeforeCommandLineProcessing(
      const CefString& process_type,
      CefRefPtr<CefCommandLine> command_line) override;
  void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) override;

  // ----- CefBrowserProcessHandler -----
  void OnContextInitialized() override;
  void OnBeforeChildProcessLaunch(
      CefRefPtr<CefCommandLine> command_line) override;

  // ----- CefRenderProcessHandler -----
  void OnContextCreated(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefV8Context> context) override;
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId target_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  CefRefPtr<CefMessageRouterRendererSide> renderer_router_;
  IMPLEMENT_REFCOUNTING(OdryssApp);
};

}  // namespace odr

#endif  // ODRYSS_APP_ODR_APP_H_
