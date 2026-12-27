// ODRYSS - Internal scheme implementation.
#include "cef/odr_scheme.h"

#include <algorithm>

#include "app/app_context.h"
#include "include/wrapper/cef_stream_resource_handler.h"
#include "platform/paths.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {

const char* const kAllowedPages[] = {
    "chrome", "start", "settings", "history", "bookmarks",
    "downloads", "extensions", "diagnostics", "error", "favicons",
    "suggest", "signal",
};

/// "favicons" maps outside ui/: it serves the user favicon cache.
bool PageAllowed(const std::string& name) {
  for (const char* p : kAllowedPages) {
    if (name == p) return true;
  }
  return false;
}

bool IsFaviconsPage(const std::string& name) { return name == "favicons"; }

std::string MimeTypeFor(const std::string& ext) {
  if (ext == ".html") return "text/html; charset=utf-8";
  if (ext == ".css") return "text/css; charset=utf-8";
  if (ext == ".js") return "text/javascript; charset=utf-8";
  if (ext == ".mjs") return "text/javascript; charset=utf-8";
  if (ext == ".json") return "application/json; charset=utf-8";
  if (ext == ".svg") return "image/svg+xml";
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".webp") return "image/webp";
  if (ext == ".ico") return "image/x-icon";
  if (ext == ".woff2") return "font/woff2";
  if (ext == ".woff") return "font/woff";
  if (ext == ".ttf") return "font/ttf";
  return "application/octet-stream";
}

/// Resolves odrss://<page>/[path] to a filesystem path.
/// Returns "" for rejected requests.
std::string ResolveResourcePath(const std::string& url) {
  std::string lower = AsciiLower(url);
  if (!StartsWith(lower, "odrss://")) return "";
  size_t host_start = 8;
  size_t host_end = url.find('/', host_start);
  std::string page = url.substr(
      host_start, host_end == std::string::npos ? std::string::npos
                                                : host_end - host_start);
  // Strip port-ish suffixes (odrss://chrome:0/ should not resolve).
  page = page.substr(0, page.find(':'));
  if (!PageAllowed(AsciiLower(page))) return "";

  std::string rel;
  if (host_end == std::string::npos || host_end + 1 >= url.size() ||
      url.find('?', host_end) == host_end + 1 ||
      url.find('#', host_end) == host_end + 1) {
    rel = "index.html";
  } else {
    size_t path_start = host_end + 1;
    size_t path_end = url.find_first_of("?#", path_start);
    rel = url.substr(path_start, path_end == std::string::npos
                                      ? std::string::npos
                                      : path_end - path_start);
  }

  // Normalize and reject traversal.
  std::vector<std::string> parts;
  for (auto& part : Split(rel, '/')) {
    if (part.empty() || part == ".") continue;
    if (part == "..") return "";
    parts.push_back(part);
  }
  std::string joined = Join(parts, "/");
  if (joined.empty()) joined = "index.html";

  if (IsFaviconsPage(page)) {
    // Favicon cache: single file names only.
    if (joined.find('/') != std::string::npos) return "";
    std::string full = PathJoin(GetFaviconsDir(), joined);
    std::string prefix = PathJoin(GetFaviconsDir(), "");
    if (!StartsWith(full, prefix)) return "";
    return full;
  }

  std::string base = AppContext::TryInstance()
                         ? AppContext::instance().ui_dir()
                         : GetUiDir();
  std::string full = PathJoin(PathJoin(base, page), joined);
  // Ensure the resolved path is still under the page directory.
  std::string prefix = PathJoin(PathJoin(base, page), "");
  if (!StartsWith(full, prefix)) return "";
  return full;
}

}  // namespace

void RegisterOdryssScheme() {
  CefRegisterSchemeHandlerFactory("odrss", "", OdryssSchemeFactory::Create());
}

CefRefPtr<OdryssSchemeFactory> OdryssSchemeFactory::Create() {
  return CefRefPtr<OdryssSchemeFactory>(new OdryssSchemeFactory());
}


CefRefPtr<CefResourceHandler> OdryssSchemeFactory::Create(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const CefString& scheme_name, CefRefPtr<CefRequest> request) {
  std::string url = request ? request->GetURL().ToString() : "";
  std::string path = ResolveResourcePath(url);
  if (path.empty() || !FileExists(path)) {
    // 404 marker page so pages can detect a bad route.
    std::string not_found =
        "<html><body><h1>404</h1><p>ODRYSS internal page not found.</p></body></html>";
    auto stream = CefStreamReader::CreateForData(
        static_cast<void*>(const_cast<char*>(not_found.data())),
        static_cast<int>(not_found.size()));
    return CefRefPtr<CefResourceHandler>(new CefStreamResourceHandler(
        404, "Not Found", "text/html; charset=utf-8", {}, stream));
  }

  std::string data;
  if (!ReadFileBytes(path, &data)) {
    return nullptr;
  }
  std::string mime = MimeTypeFor(PathExtension(path));
  ODRLOG_INFO("scheme: serving url (ext %s) as mime (len %d)",
              PathExtension(path).c_str(), static_cast<int>(mime.size()));
  CefResponse::HeaderMap headers;
  // NOTE: SetHeaderMap replaces the map built by SetMimeType, so the
  // Content-Type must be provided here explicitly.
  headers.insert(std::make_pair("Content-Type", mime));
  headers.insert(std::make_pair("X-Frame-Options", "DENY"));
  headers.insert(std::make_pair(
      "Content-Security-Policy",
      "default-src 'self' odrss:; script-src 'self' odrss:; "
      "style-src 'self' 'unsafe-inline' odrss:; img-src 'self' odrss: data: "
      "blob: https:; connect-src 'self' odrss:; frame-ancestors 'none'"));
  headers.insert(std::make_pair("Cache-Control", "no-cache"));
  auto stream = CefStreamReader::CreateForData(
      static_cast<void*>(const_cast<char*>(data.data())),
      static_cast<int>(data.size()));
  return CefRefPtr<CefResourceHandler>(new CefStreamResourceHandler(
      200, "OK", mime, headers, stream));
}

}  // namespace odr
