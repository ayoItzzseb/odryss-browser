// ODRYSS - Adblock-compatible network filter rule parser (subset).
//
// Supported syntax:
//   ||domain.com^                      host-anchored network rules
//   @@||domain.com^                    exceptions
//   /pattern/*/with-wildcards^         generic patterns
//   plainpattern                       substring patterns
//   $options                           third-party, first-party, image, script,
//                                      stylesheet, subdocument, xmlhttprequest,
//                                      document, media, font, other, popup,
//                                      important, badfilter, domain=...
// Element hiding (##, #@#, #?#) is parsed and counted but NOT applied
// (cosmetic filtering is a documented v1 gap; see LIMITATIONS.md).
#ifndef ODRYSS_PRIVACY_FILTER_RULES_H_
#define ODRYSS_PRIVACY_FILTER_RULES_H_

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace odr {

enum class FilterResourceType {
  kOther = 0,
  kScript,
  kImage,
  kStylesheet,
  kSubdocument,
  kXmlHttpRequest,
  kDocument,
  kMedia,
  kFont,
  kPopup,
};

enum class FilterOptionParty { kAny = 0, kFirstParty, kThirdParty };

enum class FilterRuleKind { kBlock = 0, kException, kCosmetic };

struct FilterRule {
  FilterRuleKind kind = FilterRuleKind::kBlock;
  std::string pattern;                    // Lowercase; may contain wildcards.
  bool host_anchored = false;             // ||...^ form.
  bool ends_with_separator = false;       // Pattern ends with '^'.
  std::string anchor_host;                // For host_anchored rules.
  bool important = false;
  bool badfilter = false;
  FilterOptionParty party = FilterOptionParty::kAny;
  uint32_t type_mask = 0;                 // Bitmask of FilterResourceType.
  bool has_type_options = false;          // True when $options constrain types.
  std::vector<std::string> domain_include;  // $domain=a.com|b.com
  std::vector<std::string> domain_exclude;

  bool AppliesToType(FilterResourceType type) const;
  bool AppliesToParty(bool third_party) const;
  bool AppliesToDomains(const std::string& page_host) const;
};

/// Parse statistics for the diagnostics page.
struct FilterParseStats {
  size_t lines = 0;
  size_t network_rules = 0;
  size_t exceptions = 0;
  size_t cosmetic_rules = 0;   // Parsed but not applied.
  size_t unsupported = 0;      // Regex, CSP, redirects, etc.
  size_t invalid = 0;
};

class FilterRuleSet {
 public:
  /// Parses one filter line. Returns false when the line is ignored.
  bool AddLine(const std::string& line);

  void AddStats(const FilterParseStats& other) {
    stats_.lines += other.lines;
    stats_.network_rules += other.network_rules;
    stats_.exceptions += other.exceptions;
    stats_.cosmetic_rules += other.cosmetic_rules;
    stats_.unsupported += other.unsupported;
    stats_.invalid += other.invalid;
  }

  const FilterParseStats& stats() const { return stats_; }

  size_t Size() const { return rules_.size(); }

  /// Result of a match check.
  struct MatchResult {
    bool blocked = false;
    bool has_match = false;
    std::string matched_filter;   // Human-readable, for diagnostics.
    bool important = false;
  };

  /// Checks the request against all rules.
  /// |url| full request URL (case preserved; matching is case-insensitive).
  /// |page_host| top-level page host or "" when unknown.
  /// |third_party| true when request host differs from page host.
  /// |type| the resource type.
  MatchResult Match(const std::string& url, const std::string& page_host,
                    bool third_party, FilterResourceType type) const;

 private:
  std::vector<FilterRule> rules_;
  // Fast lookup: host-anchored rules by anchor host.
  std::map<std::string, std::vector<size_t>> host_rules_;
  FilterParseStats stats_;
};

/// Utility: extracts the host from a URL without full URL parsing.
std::string ExtractHostFromUrl(const std::string& url);

/// Utility: true when |host| is a subdomain of |domain| (or equal).
bool IsSubdomainOf(const std::string& host, const std::string& domain);

}  // namespace odr

#endif  // ODRYSS_PRIVACY_FILTER_RULES_H_
