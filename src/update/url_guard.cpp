// ODRYSS - Download URL allow-list implementation. See url_guard.h.
#include "update/url_guard.h"

#include "update/update_config.h"
#include "util/strings.h"

namespace odr {
namespace update {

namespace {

bool IsAllowedHost(const std::string& host) {
  return host == "github.com" ||
         host == "objects.githubusercontent.com" ||
         host == "release-assets.githubusercontent.com";
}

bool ParseUrl(const std::string& url, std::string* scheme, std::string* host,
              std::string* port, std::string* path) {
  // scheme://[userinfo@]host[:port]/path?query
  size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) return false;
  *scheme = AsciiLower(url.substr(0, scheme_end));
  std::string rest = url.substr(scheme_end + 3);
  if (rest.empty()) return false;

  // Reject any userinfo ("user:pass@host") outright.
  if (rest.find('@') != std::string::npos &&
      rest.find('@') < rest.find_first_of("/?#")) {
    return false;
  }

  size_t path_start = rest.find_first_of("/?#");
  std::string authority = (path_start == std::string::npos)
                              ? rest
                              : rest.substr(0, path_start);
  *path = (path_start == std::string::npos)
              ? "/"
              : rest.substr(path_start);
  if (authority.empty()) return false;

  size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    *host = AsciiLower(authority.substr(0, colon));
    *port = authority.substr(colon + 1);
  } else {
    *host = AsciiLower(authority);
    port->clear();
  }
  if (host->empty()) return false;
  // IPv6 literals and hosts with underscores/whitespace are rejected by the
  // allow-list below anyway; reject obvious control characters everywhere.
  for (char c : url) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc == 0x7f) return false;
  }
  return true;
}

}  // namespace

const char* UrlCheckText(UrlCheck r) {
  switch (r) {
    case UrlCheck::kOk: return "ok";
    case UrlCheck::kNotHttps: return "download URL is not https";
    case UrlCheck::kBadHost: return "download host is not an official GitHub release host";
    case UrlCheck::kOutsideRepo: return "download URL is outside the configured repository";
    case UrlCheck::kMalformed: return "download URL is malformed";
    case UrlCheck::kTooLong: return "download URL is too long";
  }
  return "unknown";
}

UrlCheck CheckDownloadUrl(const std::string& url, const std::string& owner,
                          const std::string& repo) {
  if (url.size() > 2048) return UrlCheck::kTooLong;
  if (url.empty()) return UrlCheck::kMalformed;

  std::string scheme, host, port, path;
  if (!ParseUrl(url, &scheme, &host, &port, &path)) {
    return UrlCheck::kMalformed;
  }

  // Developer test mode (ODRYSS_UPDATE_TEST=1): plain http to the loopback
  // interface is allowed so the whole updater can be exercised against a
  // local server. The signature check is unaffected and still mandatory.
  if (UpdateConfig::TestMode()) {
    if (scheme == "http" && (host == "127.0.0.1" || host == "localhost") &&
        !port.empty()) {
      return UrlCheck::kOk;
    }
  }

  if (scheme != "https") return UrlCheck::kNotHttps;
  if (!port.empty() && port != "443") return UrlCheck::kMalformed;
  if (!IsAllowedHost(host)) return UrlCheck::kBadHost;

  if (host == "github.com") {
    std::string prefix = "/" + owner + "/" + repo + "/releases/download/";
    if (!StartsWith(path, prefix)) return UrlCheck::kOutsideRepo;
  }
  // The CDN hosts only ever serve assets GitHub itself redirected to; the
  // signed query string is unguessable and the payload is additionally
  // checksum-verified, so host membership is the practical check there.
  return UrlCheck::kOk;
}

}  // namespace update
}  // namespace odr
