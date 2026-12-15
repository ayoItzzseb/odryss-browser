// ODRYSS - Omnibox input classification.
//
// Pure, CEF-free logic so it can be unit tested in isolation.
#ifndef ODRYSS_NAVIGATION_URL_UTILS_H_
#define ODRYSS_NAVIGATION_URL_UTILS_H_

#include <string>

namespace odr {

enum class InputKind {
  kUrl,      // Navigable URL (may need http:// prefix added).
  kSearch,   // Search query; |search_text| is the query.
  kFile,     // File or directory path.
  kInternal, // odrss:// internal page.
};

struct ClassifiedInput {
  InputKind kind = InputKind::kSearch;
  std::string url;         // Final URL to navigate to (kUrl/kFile/kInternal).
  std::string search_text; // Query text (kSearch).
};

/// Classifies omnibox input into a navigation target.
/// |default_search_url| must contain a "%s" placeholder (or "{searchTerms}").
ClassifiedInput ClassifyInput(const std::string& raw_input,
                              const std::string& default_search_url);

/// Returns true if |host| looks like a registrable host (has a TLD-ish part).
bool LooksLikeHost(const std::string& host);

/// Returns the host portion of a URL string, or "" if not parseable.
std::string UrlHost(const std::string& url);

/// Returns true if |suffix_host| equals |host| or is a subdomain of |host|
/// (dot-separated suffix match). Both inputs must be lowercase.
bool HostMatchesSuffix(const std::string& host, const std::string& suffix_host);

/// True when the URL is one of the internal odrss:// pages.
bool IsInternalUrl(const std::string& url);

/// Rewrites a canonical internal URL (odrss://page[/path][?query][#fragment])
/// to the equivalent URL on the embedded UI server (|base_url|). Non-odrss
/// URLs are returned unchanged; an empty page falls back to "start"; the
/// port-like suffix in odrss://page:0 is stripped. |base_url| empty (server
/// not running) also returns |url| unchanged.
///
/// Why this exists: CEF's Chrome bootstrap does not render custom-scheme
/// responses as HTML (verified; see docs/ARCHITECTURE.md), so internal pages
/// must load through http://127.0.0.1:<port> while every UI surface keeps
/// using the canonical odrss:// address.
std::string OdryssUrlToLoopbackUrl(const std::string& base_url,
                                   const std::string& url);

/// Reverse of OdryssUrlToLoopbackUrl: maps an embedded-server URL under
/// |base_url| back to its canonical odrss:// form (".../page/index.html"
/// collapses to "odrss://page"). Returns |url| unchanged when it is not
/// under |base_url| (or |base_url| is empty).
std::string LoopbackUrlToOdryssUrl(const std::string& base_url,
                                   const std::string& url);

}  // namespace odr

#endif  // ODRYSS_NAVIGATION_URL_UTILS_H_
