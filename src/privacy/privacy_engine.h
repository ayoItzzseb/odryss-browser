// ODRYSS - Native content blocking engine.
//
// Owns the parsed filter rule sets, the per-site allowlist, and the blocked
// request counters. All work happens on the CEF IO/UI threads via calls from
// the request handler; heavy filter loading happens once at startup.
#ifndef ODRYSS_PRIVACY_PRIVACY_ENGINE_H_
#define ODRYSS_PRIVACY_PRIVACY_ENGINE_H_

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "privacy/filter_rules.h"

namespace odr {

class Database;
class SettingsService;

class PrivacyEngine {
 public:
  PrivacyEngine(Database* db, SettingsService* settings);

  /// Loads filter lists from |paths| (one file per path). Synchronous; call
  /// on a background task or during startup before CefInitialize.
  /// Returns the number of active network rules loaded.
  size_t LoadFilterFiles(const std::vector<std::string>& paths);

  /// Loads filter lists stored in assets/filters (EasyList, EasyPrivacy).
  size_t LoadBuiltInFilters(const std::string& filters_dir);

  /// Core decision. Called per network request (IO thread).
  /// Returns true when the request must be canceled.
  bool ShouldBlock(const std::string& request_url,
                   const std::string& page_url,
                   FilterResourceType type,
                   std::string* matched_filter);

  /// Per-site allowlist ("disable blocking on this site").
  bool IsSiteAllowlisted(const std::string& page_host) const;
  void AddSiteAllowlist(const std::string& host);
  void RemoveSiteAllowlist(const std::string& host);
  std::vector<std::string> SiteAllowlist() const;

  /// Aggregated counters (diagnostics + chrome UI badge).
  int64_t TotalBlocked() const;
  int64_t BlockedForHost(const std::string& host) const;
  FilterParseStats FilterStats() const;

  bool enabled() const { return enabled_; }
  void set_enabled(bool enabled) { enabled_ = enabled; }

  /// True when any filter rules are loaded (engine can be enabled but empty).
  bool HasRules() const;

 private:
  struct HostCounter {
    int64_t today = 0;
    int64_t total = 0;
  };

  void IncrementCounter(const std::string& host);
  void LoadCountersFromDb();
  void PersistCounter(const std::string& host, const HostCounter& counter);
  void ResetCounters();

  Database* db_;
  SettingsService* settings_;
  std::unique_ptr<FilterRuleSet> rules_;
  mutable std::mutex mutex_;
  std::map<std::string, std::string> allowlist_;  // host -> "" (set semantics)
  std::map<std::string, HostCounter> counters_;
  std::string today_key_;
  std::atomic<bool> enabled_{true};
};

}  // namespace odr

#endif  // ODRYSS_PRIVACY_PRIVACY_ENGINE_H_
