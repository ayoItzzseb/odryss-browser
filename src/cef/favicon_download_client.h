// ODRYSS - Favicon fetcher: CefURLRequestClient that downloads site icons
// off the page path (no page CORS involvement) and caches them per host.
#ifndef ODRYSS_CEF_FAVICON_DOWNLOAD_CLIENT_H_
#define ODRYSS_CEF_FAVICON_DOWNLOAD_CLIENT_H_

#include <string>

#include "include/cef_urlrequest.h"

namespace odr {

class FaviconDownloadClient : public CefURLRequestClient {
 public:
  FaviconDownloadClient(std::string target_path, std::string host);

  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override;
  void OnDownloadData(CefRefPtr<CefURLRequest> request,
                      const void* data, size_t data_length) override;
  bool GetAuthCredentials(bool is_proxy, const CefString& host, int port,
                          const CefString& realm, const CefString& scheme,
                          CefRefPtr<CefAuthCallback> callback) override {
    return false;
  }
  void OnUploadProgress(CefRefPtr<CefURLRequest> request, int64_t sent,
                        int64_t total) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest> request, int64_t current,
                          int64_t total) override {}

 private:
  std::string target_path_;
  std::string host_;
  std::string buffer_;
  IMPLEMENT_REFCOUNTING(FaviconDownloadClient);
};

}  // namespace odr

#endif  // ODRYSS_CEF_FAVICON_DOWNLOAD_CLIENT_H_
