// ODRYSS - Request handler implementation.
#include "cef/request_handler.h"

#include <ctime>

#include "app/app_context.h"
#include "cef/client_handler.h"
#include "cef/main_window.h"
#include "cef/telegram_policy.h"
#include "privacy/privacy_engine.h"
#include "tabs/tab_manager.h"
#include "util/json.h"
#include "util/log.h"

namespace odr {

namespace {

FilterResourceType ResourceTypeFromRequest(CefRefPtr<CefRequest> request) {
  switch (request->GetResourceType()) {
    case RT_SCRIPT: return FilterResourceType::kScript;
    case RT_IMAGE: return FilterResourceType::kImage;
    case RT_STYLESHEET: return FilterResourceType::kStylesheet;
    case RT_SUB_FRAME: return FilterResourceType::kSubdocument;
    case RT_XHR: return FilterResourceType::kXmlHttpRequest;
    case RT_MAIN_FRAME: return FilterResourceType::kDocument;
    case RT_MEDIA: return FilterResourceType::kMedia;
    case RT_FONT_RESOURCE: return FilterResourceType::kFont;
    default: return FilterResourceType::kOther;
  }
}

}  // namespace

OdryssRequestHandler::OdryssRequestHandler(ClientHandler* owner)
    : owner_(owner) {}

// ----- CefRequestHandler -----

CefRefPtr<CefResourceRequestHandler> OdryssRequestHandler::
    GetResourceRequestHandler(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame,
                              CefRefPtr<CefRequest> request,
                              bool is_navigation, bool is_download,
                              const CefString& request_initiator,
                              bool& disable_default_handling) {
  return this;
}

bool OdryssRequestHandler::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                                          CefRefPtr<CefFrame> frame,
                                          CefRefPtr<CefRequest> request,
                                          bool user_gesture, bool is_redirect) {
  // Keep the message router in sync before delegating.
  if (owner_->router()) owner_->router()->OnBeforeBrowse(browser, frame);
  if (owner_->role() == ClientHandler::Role::kTelegram && frame->IsMain()) {
    const std::string url = request->GetURL().ToString();
    const auto action = DecideTelegramNavigation(url, user_gesture, is_redirect);
    if (action == TelegramNavigationAction::kOpenExternalTab) {
      if (owner_->owner_window())
        owner_->owner_window()->OpenPopupAsTab(url, false);
      return true;
    }
    if (action == TelegramNavigationAction::kBlock) return true;
  }
  return false;  // Allow navigation.
}

void OdryssRequestHandler::OnRenderProcessTerminated(
    CefRefPtr<CefBrowser> browser, TerminationStatus status, int error_code,
    const CefString& error_string) {
  if (owner_->router()) owner_->router()->OnRenderProcessTerminated(browser);
  ODRLOG_WARN("renderer terminated (status=%d)", static_cast<int>(status));
  // Crash the tab gracefully: reload the error page only for main frames.
  if (owner_->role() == ClientHandler::Role::kContent && owner_->tab_id() > 0) {
    TabManager* tabs = owner_->owner_window()->tabs();
    Tab* tab = tabs->Find(owner_->tab_id());
    if (tab) {
      tabs->OnTabLoadError(owner_->tab_id(), tab->url,
                           -1, "The page process terminated unexpectedly");
    }
  }
}

bool OdryssRequestHandler::GetAuthCredentials(
    CefRefPtr<CefBrowser> browser, const CefString& origin_url, bool is_proxy,
    const CefString& host, int port, const CefString& realm,
    const CefString& scheme, CefRefPtr<CefAuthCallback> callback) {
  // No credential caching: cancel unless the user is prompted by the
  // chrome runtime dialogs. Documented limitation (LIMITATIONS.md).
  return false;
}

bool OdryssRequestHandler::OnCertificateError(
    CefRefPtr<CefBrowser> browser, cef_errorcode_t cert_error,
    const CefString& request_url, CefRefPtr<CefSSLInfo> ssl_info,
    CefRefPtr<CefCallback> callback) {
  // SECURITY: certificate errors are never bypassed. The error page shows.
  ODRLOG_WARN("certificate error %d on a page load", static_cast<int>(cert_error));
  return false;  // Deny; CEF/Chromium renders its interstitial.
}

// ----- CefResourceRequestHandler -----

cef_return_value_t OdryssRequestHandler::OnBeforeResourceLoad(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, CefRefPtr<CefCallback> callback) {
  auto ctx = AppContext::TryInstance();
  if (!ctx) return RV_CONTINUE;

  PrivacyEngine* privacy = ctx->privacy();
  if (!privacy) return RV_CONTINUE;

  std::string url = request->GetURL().ToString();
  // The privacy engine wants the top-level page host; GetMainFrame provides
  // the primary document regardless of which frame triggered the request.
  std::string page_url;
  CefRefPtr<CefFrame> main_frame = browser ? browser->GetMainFrame() : nullptr;
  if (main_frame) {
    page_url = main_frame->GetURL().ToString();
  }

  std::string matched;
  if (privacy->ShouldBlock(url, page_url,
                           ResourceTypeFromRequest(request), &matched)) {
    auto ev = json::Value::Object();
    ev->Set("total", json::MakeInt(privacy->TotalBlocked()));
    AppContext::instance().events().Notify("privacy.blocked", ev->Serialize());
    return RV_CANCEL;
  }
  return RV_CONTINUE;
}

}  // namespace odr
