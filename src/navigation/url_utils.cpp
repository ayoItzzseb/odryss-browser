// ODRYSS - Omnibox input classification implementation.
#include "navigation/url_utils.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "util/strings.h"

namespace odr {

namespace {

bool HasScheme(const std::string& s, const char* scheme) {
  return StartsWith(AsciiLower(s), scheme);
}

// Common TLD set for the "looks like a host" heuristic. Deliberately small:
// the omnibox falls back to search when unsure, which is the safe behavior.
const char* const kCommonTlds[] = {
    "com", "org", "net", "edu", "gov", "mil", "int", "io", "dev", "app",
    "ai", "co", "me", "de", "fr", "uk", "nl", "se", "no", "jp", "cn", "ru",
    "us", "info", "xyz", "online", "site", "store", "tech", "cloud", "page",
};

bool IsAllDigitsOrDots(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') return false;
  }
  return true;
}

bool ValidIpv4(const std::string& s) {
  if (!IsAllDigitsOrDots(s)) return false;
  auto parts = Split(s, '.');
  if (parts.size() != 4) return false;
  for (const auto& p : parts) {
    if (p.empty() || p.size() > 3) return false;
    for (char c : p) {
      if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    int v = std::atoi(p.c_str());
    if (v > 255) return false;
  }
  return true;
}

bool IsPortOrColonSuffix(const std::string& s) {
  // Everything after the last ':' must be digits (port).
  size_t pos = s.find_last_of(':');
  if (pos == std::string::npos) return true;
  std::string port = s.substr(pos + 1);
  if (port.empty()) return true;
  for (char c : port) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

std::string BuildSearchUrl(const std::string& query,
                           const std::string& search_url) {
  if (search_url.empty()) return "";
  std::string encoded;
  encoded.reserve(query.size() * 2);
  for (char c : query) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      encoded.push_back(c);
    } else if (c == ' ') {
      encoded.push_back('+');
    } else {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned char>(c));
      encoded += buf;
    }
  }
  std::string url = search_url;
  size_t pos = url.find("%s");
  if (pos != std::string::npos) {
    url.replace(pos, 2, encoded);
    return url;
  }
  pos = url.find("{searchTerms}");
  if (pos != std::string::npos) {
    url.replace(pos, 13, encoded);
    return url;
  }
  return "";
}

}  // namespace

bool LooksLikeHost(const std::string& host) {
  if (host.empty()) return false;
  std::string h = AsciiLower(host);
  // Strip credentials if someone typed user@host.
  size_t at = h.find('@');
  if (at != std::string::npos) h = h.substr(at + 1);
  if (!IsPortOrColonSuffix(h)) return false;
  size_t colon = h.find_last_of(':');
  if (colon != std::string::npos) h = h.substr(0, colon);
  if (h.empty()) return false;

  if (ValidIpv4(h)) return true;
  if (AsciiLower(host) == "localhost") return true;

  // Reject obvious non-hosts: spaces, most punctuation.
  for (char c : h) {
    if (std::isspace(static_cast<unsigned char>(c))) return false;
    if (c == '?' || c == '#' || c == '/' || c == '\\') return false;
    if (c == '"' || c == '\'' || c == '<' || c == '>' || c == '|') return false;
  }
  if (h.find('.') == std::string::npos) return false;  // Single words -> search.

  size_t last_dot = h.find_last_of('.');
  std::string tld = h.substr(last_dot + 1);
  if (tld.empty()) return false;
  // TLD must be letters (or punycode xn-- prefix).
  for (char c : tld) {
    if (!std::isalpha(static_cast<unsigned char>(c))) return false;
  }
  for (const char* t : kCommonTlds) {
    if (tld == t) return true;
  }
  // Two-letter country codes are acceptable (de, nl, uk, ...).
  if (tld.size() == 2) return true;
  if (StartsWith(tld, "xn--")) return true;
  return false;
}

std::string UrlHost(const std::string& url) {
  std::string lower = AsciiLower(url);
  size_t scheme_end = lower.find("://");
  if (scheme_end == std::string::npos) return "";
  size_t host_start = scheme_end + 3;
  size_t host_end = url.find('/', host_start);
  std::string authority = url.substr(
      host_start, host_end == std::string::npos ? std::string::npos : host_end - host_start);
  // Strip credentials.
  size_t at = authority.find('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  // Strip port.
  size_t colon = authority.find_last_of(':');
  if (colon != std::string::npos) {
    bool port_only = true;
    for (size_t i = colon + 1; i < authority.size(); ++i) {
      if (!std::isdigit(static_cast<unsigned char>(authority[i]))) {
        port_only = false;
        break;
      }
    }
    // Do not strip the colon of an IPv6 address without port digits after it.
    if (port_only && authority.find(']') == std::string::npos) {
      authority = authority.substr(0, colon);
    } else if (authority.find(']') != std::string::npos &&
               colon > authority.find(']')) {
      authority = authority.substr(0, colon);
    }
  }
  return AsciiLower(authority);
}

bool HostMatchesSuffix(const std::string& host, const std::string& suffix_host) {
  if (host.empty() || suffix_host.empty()) return false;
  if (host == suffix_host) return true;
  if (host.size() > suffix_host.size() &&
      host.compare(host.size() - suffix_host.size(), suffix_host.size(),
                   suffix_host) == 0 &&
      host[host.size() - suffix_host.size() - 1] == '.') {
    return true;
  }
  return false;
}

bool IsInternalUrl(const std::string& url) {
  // Internal pages use the odrss scheme or the embedded loopback UI server.
  return StartsWith(AsciiLower(url), "odrss://") ||
         StartsWith(AsciiLower(url), "http://127.0.0.1:");
}

ClassifiedInput ClassifyInput(const std::string& raw_input,
                              const std::string& default_search_url) {
  ClassifiedInput out;
  std::string input = Trim(raw_input);
  if (input.empty()) {
    out.kind = InputKind::kSearch;
    return out;
  }

  std::string lower = AsciiLower(input);

  // Internal pages.
  if (HasScheme(input, "odrss://")) {
    out.kind = InputKind::kInternal;
    out.url = input;
    return out;
  }

  // Explicit schemes we hand to the engine as-is.
  const char* const schemes[] = {"http://", "https://", "file://", "ftp://",
                                 "about:", "chrome://", "view-source:",
                                 "data:", "blob:", "file:"};
  for (const char* s : schemes) {
    if (HasScheme(input, s)) {
      out.kind = InputKind::kUrl;
      out.url = input;
      return out;
    }
  }

  // "example.com:8080/path" typed with a port and no scheme.
  // Windows paths: C:\... or \\server\share.
  if (input.size() >= 3 && input[1] == ':' &&
      (input[2] == '\\' || input[2] == '/')) {
    out.kind = InputKind::kFile;
    out.url = "file:///" + input;
    return out;
  }
  if (StartsWith(input, "\\\\")) {
    out.kind = InputKind::kFile;
    out.url = "file:" + input;
    return out;
  }

  // Strip a leading space accidentally kept by the omnibox trim.
  size_t space = input.find(' ');
  if (space == std::string::npos) {
    std::string candidate = AsciiLower(input);
    size_t slash = candidate.find('/');
    std::string host_part =
        slash == std::string::npos ? candidate : candidate.substr(0, slash);
    if (LooksLikeHost(host_part)) {
      out.kind = InputKind::kUrl;
      out.url = "http://" + input;
      return out;
    }
  } else {
    // "example.com something" -> treat prefix as potential host only if the
    // rest looks like a path/query on that host; default to host navigation
    // when the text before the first slash is a valid host.
    std::string before_space = AsciiLower(input.substr(0, space));
    size_t slash = before_space.find('/');
    std::string host_part =
        slash == std::string::npos ? before_space : before_space.substr(0, slash);
    if (LooksLikeHost(host_part)) {
      out.kind = InputKind::kUrl;
      out.url = "http://" + input;
      return out;
    }
  }

  out.kind = InputKind::kSearch;
  out.search_text = input;
  out.url = BuildSearchUrl(input, default_search_url);
  return out;
}

std::string OdryssUrlToLoopbackUrl(const std::string& base_url,
                                   const std::string& url) {
  if (base_url.empty()) return url;
  std::string lower = AsciiLower(url);
  if (!StartsWith(lower, "odrss://")) return url;

  constexpr size_t kSchemeLen = 8;  // "odrss://"
  // Split into page (up to the first '/', '?' or '#') and the rest. This
  // preserves query/fragment parts even when there is no path component
  // (odrss://settings#updates must not lose its fragment).
  size_t rest = url.find_first_of("/?#", kSchemeLen);
  std::string page = url.substr(kSchemeLen,
                                rest == std::string::npos
                                    ? std::string::npos
                                    : rest - kSchemeLen);
  // Strip a port-ish suffix (odryss://chrome:0/ must not resolve to a page
  // named "chrome:0").
  page = page.substr(0, page.find(':'));
  if (page.empty()) page = "start";

  std::string path = "index.html";
  std::string extra;
  if (rest != std::string::npos) {
    std::string tail = url.substr(rest);
    if (tail[0] == '/') {
      size_t cut = tail.find_first_of("?#");
      std::string p = tail.substr(1, cut == std::string::npos
                                          ? std::string::npos
                                          : cut - 1);
      extra = cut == std::string::npos ? "" : tail.substr(cut);
      // Empty path (odrss://page/) stays index.html; "." segments are
      // dropped, ".." rejects the mapping (the server re-checks anyway).
      if (!p.empty()) {
        std::vector<std::string> parts;
        bool ok = true;
        for (auto& part : Split(p, '/')) {
          if (part.empty() || part == ".") continue;
          if (part == "..") { ok = false; break; }
          parts.push_back(part);
        }
        if (ok && !parts.empty()) path = Join(parts, "/");
      }
    } else {
      // Starts with '?' or '#'.
      extra = tail;
    }
  }

  return base_url + "/" + page + "/" + path + extra;
}

std::string LoopbackUrlToOdryssUrl(const std::string& base_url,
                                   const std::string& url) {
  if (base_url.empty()) return url;
  if (url.compare(0, base_url.size(), base_url) != 0) return url;
  std::string rest = url.substr(base_url.size());
  if (rest.empty() || rest[0] != '/') return url;
  rest = rest.substr(1);
  if (rest.empty()) return url;

  // rest = "<page>[/<path>][?query][#fragment]" -> odrss://page[/path][...]
  size_t cut = rest.find_first_of("?#");
  std::string path_part = rest.substr(0, cut);
  std::string extra = cut == std::string::npos ? "" : rest.substr(cut);

  size_t slash = path_part.find('/');
  std::string page = slash == std::string::npos
                         ? path_part
                         : path_part.substr(0, slash);
  std::string sub = slash == std::string::npos ? "" : path_part.substr(slash);
  if (page.empty()) return url;
  // ".../page/index.html" collapses to the bare page address; sub-paths and
  // non-HTML files keep their path so e.g. odrss://favicons/x.png round-trips.
  if (sub == "/index.html") sub.clear();
  if (!sub.empty() && sub[0] != '/') return url;  // malformed; keep as-is
  return "odrss://" + page + sub + extra;
}

}  // namespace odr
