// ODRYSS - Adblock filter parser implementation.
#include "privacy/filter_rules.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "util/strings.h"

namespace odr {

namespace {

// Order must match FilterResourceType.
const char* const kTypeOptionNames[] = {
    "other", "script", "image", "stylesheet", "subdocument",
    "xmlhttprequest", "document", "media", "font", "popup",
};

bool TypeOptionToMask(const std::string& opt, uint32_t* mask, bool* negated) {
  std::string o = opt;
  bool neg = false;
  if (!o.empty() && o[0] == '~') {
    neg = true;
    o = o.substr(1);
  }
  *negated = neg;
  for (uint32_t i = 0; i < sizeof(kTypeOptionNames) / sizeof(kTypeOptionNames[0]); ++i) {
    if (o == kTypeOptionNames[i]) {
      *mask = (1u << i);
      return true;
    }
  }
  return false;
}

// A '^' separator stands for any character that is not alphanumeric, or the
// end of the URL.
bool IsSeparatorChar(char c) {
  return !(std::isalnum(static_cast<unsigned char>(c)) || c == '_' ||
           c == '-' || c == '.' || c == '%');
}

/// Wildcard matcher supporting '*' (any run) and '^' (one separator char or
/// end-of-input). PREFIX semantics: the pattern must match starting at
/// |start|; the rest of |url| may be anything. Used by Match below.
bool WildcardMatchFrom(const std::string& pattern, const std::string& url,
                       size_t start) {
  size_t p = 0;
  size_t u = start;
  size_t star_p = std::string::npos;
  size_t star_u = 0;
  while (u < url.size()) {
    if (p == pattern.size()) return true;  // Prefix match; tail ignored.
    char pc = pattern[p];
    if (pc == '*') {
      star_p = p++;
      star_u = u;
      continue;
    }
    if (pc == '^') {
      if (IsSeparatorChar(url[u]) || u == url.size() - 1) {
        // '^' consumes one separator char; a trailing separator may also
        // stand for end-of-input, which the prefix rule accepts.
        ++p;
        if (u == url.size() - 1 && p == pattern.size()) return true;
        ++u;
        continue;
      }
    } else if (std::tolower(static_cast<unsigned char>(pc)) ==
               std::tolower(static_cast<unsigned char>(url[u]))) {
      ++p;
      ++u;
      continue;
    }
    if (star_p != std::string::npos) {
      p = star_p + 1;
      u = ++star_u;
      continue;
    }
    return false;
  }
  // URL exhausted: remaining pattern must be only wildcards/separators.
  while (p < pattern.size() && (pattern[p] == '*' || pattern[p] == '^')) ++p;
  return p == pattern.size();
}

/// Literal prefix of |pattern| up to the first wildcard character.
std::string LeadingLiteral(const std::string& pattern) {
  std::string out;
  for (char c : pattern) {
    if (c == '*' || c == '^') break;
    out.push_back(c);
  }
  return out;
}

std::string StripEnd(const std::string& s, const char* suffix) {
  size_t n = std::strlen(suffix);
  if (s.size() >= n && s.compare(s.size() - n, n, suffix) == 0) {
    return s.substr(0, s.size() - n);
  }
  return s;
}

}  // namespace

bool FilterRule::AppliesToType(FilterResourceType type) const {
  if (!has_type_options) return true;
  uint32_t bit = 1u << static_cast<uint32_t>(type);
  return (type_mask & bit) != 0;
}

bool FilterRule::AppliesToParty(bool third_party) const {
  if (party == FilterOptionParty::kAny) return true;
  return third_party ? party == FilterOptionParty::kThirdParty
                     : party == FilterOptionParty::kFirstParty;
}

bool FilterRule::AppliesToDomains(const std::string& page_host) const {
  if (domain_include.empty() && domain_exclude.empty()) return true;
  if (!domain_exclude.empty()) {
    for (const auto& d : domain_exclude) {
      if (IsSubdomainOf(page_host, d)) return false;
    }
  }
  if (domain_include.empty()) return true;
  for (const auto& d : domain_include) {
    if (IsSubdomainOf(page_host, d)) return true;
  }
  return false;
}

std::string ExtractHostFromUrl(const std::string& url) {
  std::string lower = AsciiLower(url);
  size_t scheme = lower.find("://");
  if (scheme == std::string::npos) return "";
  size_t start = scheme + 3;
  if (start > url.size()) return "";
  size_t end = url.find('/', start);
  std::string authority = url.substr(
      start, end == std::string::npos ? std::string::npos : end - start);
  size_t at = authority.find('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  size_t colon = authority.find_last_of(':');
  if (colon != std::string::npos && authority.find(']') == std::string::npos) {
    authority = authority.substr(0, colon);
  }
  return AsciiLower(authority);
}

bool IsSubdomainOf(const std::string& host, const std::string& domain) {
  if (host.empty() || domain.empty()) return false;
  if (host == domain) return true;
  if (host.size() > domain.size() &&
      host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
      host[host.size() - domain.size() - 1] == '.') {
    return true;
  }
  return false;
}

bool FilterRuleSet::AddLine(const std::string& raw) {
  ++stats_.lines;
  std::string line = Trim(raw);
  if (line.empty() || line[0] == '!' || line[0] == '[' || line[0] == '#' ) {
    if (!line.empty() && line[0] == '#' && line.find("#%#") == std::string::npos &&
        line.find(":has(") == std::string::npos) {
      // Comment lines starting with # are metadata headers.
    }
    if (line.empty() || line[0] == '!' || line[0] == '[') return false;
  }

  // Element hiding: ##, #@#, #?# , #$#, #@$#
  size_t hiding_pos = line.find("##");
  if (hiding_pos == std::string::npos) hiding_pos = line.find("#@#");
  if (hiding_pos != std::string::npos) {
    // Cosmetic rule; count and ignore (not applied in v1).
    ++stats_.cosmetic_rules;
    return true;
  }

  FilterRuleKind kind = FilterRuleKind::kBlock;
  std::string body = line;
  if (StartsWith(body, "@@")) {
    kind = FilterRuleKind::kException;
    body = body.substr(2);
  }

  // Split options.
  std::string options;
  size_t dollar = body.find('$');
  if (dollar != std::string::npos) {
    // Do not confuse with regex rules /.../ which we do not support.
    options = body.substr(dollar + 1);
    body = body.substr(0, dollar);
  }

  FilterRule rule;
  rule.kind = kind;

  if (body.size() > 1 && body.front() == '/' && body.back() == '/' &&
      body.find('*') != std::string::npos && options.find("regex") == std::string::npos) {
    // Likely a regex rule; unsupported.
    ++stats_.unsupported;
    return false;
  }
  if (options.find("csp=") != std::string::npos ||
      options.find("redirect") != std::string::npos ||
      options.find("removeparam") != std::string::npos ||
      options.find("mp4") != std::string::npos ||
      options.find("permissions") != std::string::npos) {
    ++stats_.unsupported;
    return false;
  }

  // Parse options.
  bool have_important = false;
  if (!options.empty()) {
    for (auto& opt : Split(options, ',')) {
      opt = Trim(opt);
      if (opt.empty()) continue;
      if (opt == "important") {
        have_important = true;
      } else if (opt == "badfilter") {
        rule.badfilter = true;
      } else if (opt == "third-party") {
        rule.party = FilterOptionParty::kThirdParty;
      } else if (opt == "first-party") {
        rule.party = FilterOptionParty::kFirstParty;
      } else if (opt == "~third-party") {
        rule.party = FilterOptionParty::kFirstParty;
      } else if (opt == "~first-party") {
        rule.party = FilterOptionParty::kThirdParty;
      } else if (StartsWith(opt, "domain=")) {
        for (auto& d : Split(opt.substr(7), '|')) {
          d = Trim(d);
          if (d.empty()) continue;
          if (d[0] == '~') rule.domain_exclude.push_back(AsciiLower(d.substr(1)));
          else rule.domain_include.push_back(AsciiLower(d));
        }
      } else if (StartsWith(opt, "match-case")) {
        // Ignored: we always match case-insensitively.
      } else {
        uint32_t mask = 0;
        bool negated = false;
        if (TypeOptionToMask(opt, &mask, &negated)) {
          rule.has_type_options = true;
          if (negated) {
            rule.type_mask &= ~mask;
          } else {
            rule.type_mask |= mask;
          }
        } else {
          ++stats_.unsupported;
          return false;
        }
      }
    }
    if (have_important) rule.important = true;
  }

  // Empty pattern with only options cannot match.
  if (body.empty()) {
    ++stats_.invalid;
    return false;
  }

  // Host-anchored.
  if (StartsWith(body, "||")) {
    rule.host_anchored = true;
    body = body.substr(2);
    size_t sep = body.find_first_of("^/*|");
    rule.anchor_host = AsciiLower(
        sep == std::string::npos ? body : body.substr(0, sep));
    // anchor_host may itself contain '*' (rare); keep simple prefix match.
  } else if (body[0] == '|') {
    // Left-anchored full-URL rule: treat as substring with no fast path.
  }
  if (EndsWith(body, "|")) {
    body = StripEnd(body, "|");
  }

  if (EndsWith(body, "^")) {
    rule.ends_with_separator = true;
    body = StripEnd(body, "^");
  }

  if (body.empty() && !rule.host_anchored) {
    ++stats_.invalid;
    return false;
  }

  rule.pattern = AsciiLower(body);
  if (rule.host_anchored && rule.anchor_host.empty()) {
    ++stats_.invalid;
    return false;
  }

  if (rule.kind == FilterRuleKind::kException) {
    ++stats_.exceptions;
  } else {
    ++stats_.network_rules;
  }

  size_t index = rules_.size();
  rules_.push_back(rule);
  if (rule.host_anchored && !rule.anchor_host.empty()) {
    host_rules_[rule.anchor_host].push_back(index);
  }
  return true;
}

FilterRuleSet::MatchResult FilterRuleSet::Match(
    const std::string& url, const std::string& page_host, bool third_party,
    FilterResourceType type) const {
  MatchResult result;
  std::string lower_url = AsciiLower(url);
  std::string host = AsciiLower(ExtractHostFromUrl(url));

  // Collect candidate rules: host-anchored (every domain suffix chain) + all
  // generic rules. Generic rules are checked only if no host rule decided.
  std::vector<const FilterRule*> candidates;

  auto add_host_rules = [&](const std::string& h) {
    auto it = host_rules_.find(h);
    if (it != host_rules_.end()) {
      for (size_t idx : it->second) candidates.push_back(&rules_[idx]);
    }
  };
  std::string cursor = host;
  while (!cursor.empty()) {
    add_host_rules(cursor);
    size_t dot = cursor.find('.');
    if (dot == std::string::npos) break;
    cursor = cursor.substr(dot + 1);
  }
  // Generic rules stored with empty anchor are NOT in host_rules_; they are
  // iterated in a second pass below.

  const FilterRule* blocked_by = nullptr;
  const FilterRule* exception_by = nullptr;
  const FilterRule* important_by = nullptr;

  auto consider = [&](const FilterRule& rule) {
    if (rule.badfilter) return;
    if (!rule.AppliesToType(type) || !rule.AppliesToParty(third_party)) return;
    if (!rule.AppliesToDomains(page_host)) return;

    bool matches = false;
    if (rule.host_anchored) {
      // ||host matches at the start of a domain or immediately after '/',
      // ':' or '.', allowing anchor hosts to appear in query strings too.
      size_t search_pos = 0;
      while ((search_pos = lower_url.find(rule.anchor_host, search_pos)) !=
             std::string::npos) {
        bool valid_anchor =
            search_pos == 0 ||
            lower_url[search_pos - 1] == '/' || lower_url[search_pos - 1] == ':' ||
            lower_url[search_pos - 1] == '.' || lower_url[search_pos - 1] == '?' ||
            lower_url[search_pos - 1] == '&' || lower_url[search_pos - 1] == '=';
        if (valid_anchor &&
            WildcardMatchFrom(rule.pattern, lower_url, search_pos)) {
          matches = true;
          break;
        }
        search_pos += rule.anchor_host.size();
      }
      if (!matches) return;
    } else {
      // Fast path: jump to occurrences of the leading literal segment.
      std::string literal = LeadingLiteral(rule.pattern);
      if (!literal.empty()) {
        size_t search_pos = 0;
        int tried = 0;
        while ((search_pos = lower_url.find(literal, search_pos)) !=
               std::string::npos) {
          if (WildcardMatchFrom(rule.pattern, lower_url, search_pos)) {
            matches = true;
            break;
          }
          search_pos += literal.size();
          if (++tried > 64) break;  // Pathological pattern; give up.
        }
      } else {
        // Pattern starts with a wildcard: scan positions (capped).
        for (size_t pos = 0; pos <= lower_url.size() && !matches; ++pos) {
          if (pos > 256) break;
          matches = WildcardMatchFrom(rule.pattern, lower_url, pos);
        }
      }
    }
    if (!matches) return;

    if (rule.kind == FilterRuleKind::kException) {
      if (!exception_by || (rule.important && !exception_by->important)) {
        exception_by = &rule;
      }
    } else if (rule.kind == FilterRuleKind::kBlock) {
      if (rule.important) {
        if (!important_by || rule.pattern.size() > important_by->pattern.size()) {
          important_by = &rule;
        }
      } else if (!blocked_by || rule.pattern.size() > blocked_by->pattern.size()) {
        blocked_by = &rule;
      }
    }
  };

  for (const FilterRule* rule_ptr : candidates) {
    if (rule_ptr) consider(*rule_ptr);
  }
  for (const FilterRule& rule : rules_) {
    if (rule.host_anchored) continue;  // Already considered via fast path.
    consider(rule);
  }

  const FilterRule* decision = nullptr;
  if (important_by) {
    decision = important_by;  // $important overrides exceptions.
  } else if (exception_by) {
    decision = nullptr;  // Exception wins over normal blocks.
  } else {
    decision = blocked_by;
  }

  if (decision) {
    result.has_match = true;
    result.blocked = true;
    result.important = decision->important;
    result.matched_filter =
        (decision->host_anchored ? "||" : "") + decision->pattern +
        (decision->ends_with_separator ? "^" : "");
  } else if (exception_by) {
    result.has_match = true;
    result.blocked = false;
    result.matched_filter = "@@" + exception_by->pattern;
  }
  return result;
}

}  // namespace odr
