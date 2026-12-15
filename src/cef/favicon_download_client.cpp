// ODRYSS - Favicon fetcher implementation.
#include "cef/favicon_download_client.h"

#include <ctime>

#include "app/app_context.h"
#include "storage/database.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {

int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

}  // namespace

FaviconDownloadClient::FaviconDownloadClient(std::string target_path,
                                             std::string host)
    : target_path_(std::move(target_path)), host_(std::move(host)) {}

void FaviconDownloadClient::OnRequestComplete(
    CefRefPtr<CefURLRequest> request) {
  if (request->GetRequestStatus() != UR_SUCCESS || buffer_.empty() ||
      buffer_.size() > 512 * 1024) {
    return;
  }
  if (!WriteFileBytes(target_path_, buffer_)) {
    return;
  }
  if (AppContext::TryInstance()) {
    Database* db = AppContext::instance().db();
    if (db) {
      auto stmt = db->Prepare(
          "INSERT INTO favicons(host, path, updated_ms) VALUES(?,?,?) "
          "ON CONFLICT(host) DO UPDATE SET path=excluded.path, "
          "updated_ms=excluded.updated_ms");
      stmt.Bind(1, host_);
      stmt.Bind(2, target_path_);
      stmt.Bind(3, NowMs());
      stmt.Step();
    }
  }
}

void FaviconDownloadClient::OnDownloadData(CefRefPtr<CefURLRequest> request,
                                           const void* data,
                                           size_t data_length) {
  buffer_.append(static_cast<const char*>(data), data_length);
  if (buffer_.size() > 1024 * 1024) {
    request->Cancel();
  }
}

}  // namespace odr
