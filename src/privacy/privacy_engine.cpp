// ODRYSS - Privacy engine implementation.
#include "privacy/privacy_engine.h"

#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string_view>

#include "navigation/url_utils.h"
#include "settings/settings_service.h"
#include "storage/database.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {

std::string TodayKey() {
  std::time_t now = std::time(nullptr);
  std::tm tm_now{};
#if defined(_WIN32)
  localtime_s(&tm_now, &now);
#else
  localtime_r(&now, &tm_now);
#endif
  char buf[16];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm_now);
  return buf;
}

std::string StripWww(const std::string& host) {
  if (StartsWith(host, "www.")) return host.substr(4);
  return host;
}

}  // namespace

PrivacyEngine::PrivacyEngine(Database* db, SettingsService* settings)
    : db_(db), settings_(settings) {
  enabled_ = settings ? settings->GetBool(SettingsService::kAdblockEnabled, true)
                      : true;
  today_key_ = TodayKey();
  LoadCountersFromDb();
  if (db_) {
    auto stmt = db_->Prepare("SELECT key FROM filter_state WHERE key LIKE 'allow_%'");
    std::lock_guard<std::mutex> lock(mutex_);
    while (stmt.Step() == 100) {
      allowlist_[stmt.ColumnText(0).substr(6)] = "";
    }
  }
}

size_t PrivacyEngine::LoadFilterFiles(const std::vector<std::string>& paths) {
  auto new_rules = std::make_unique<FilterRuleSet>();
  for (const auto& path : paths) {
    std::string data;
    if (!ReadFileBytes(path, &data)) {
      ODRLOG_WARN("privacy: cannot read filter file (path withheld)");
      continue;
    }
    size_t added = 0;
    size_t start = 0;
    while (start < data.size()) {
      size_t end = data.find('\n', start);
      if (end == std::string::npos) end = data.size();
      std::string_view line(data.data() + start, end - start);
      if (new_rules->AddLine(std::string(line))) ++added;
      start = end + 1;
    }
    ODRLOG_INFO("privacy: loaded %zu rules from a filter file", added);
  }
  size_t total = new_rules->Size();
  std::lock_guard<std::mutex> lock(mutex_);
  rules_ = std::move(new_rules);
  return total;
}

size_t PrivacyEngine::LoadBuiltInFilters(const std::string& filters_dir) {
  std::vector<std::string> paths;
  std::string easylist = PathJoin(filters_dir, "easylist.txt");
  std::string easyprivacy = PathJoin(filters_dir, "easyprivacy.txt");
  if (FileExists(easylist)) paths.push_back(easylist);
  if (FileExists(easyprivacy)) paths.push_back(easyprivacy);
  if (paths.empty()) {
    ODRLOG_WARN("privacy: no filter lists found; blocking disabled until fetched");
    return 0;
  }
  size_t n = LoadFilterFiles(paths);
  if (db_) {
    auto stmt = db_->Prepare(
        "INSERT INTO filter_state(key, value) VALUES('rules_loaded', ?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    stmt.Bind(1, std::to_string(n));
    stmt.Step();
  }
  return n;
}

bool PrivacyEngine::ShouldBlock(const std::string& request_url,
                                const std::string& page_url,
                                FilterResourceType type,
                                std::string* matched_filter) {
  if (!enabled_) return false;
  if (IsInternalUrl(request_url)) return false;

  std::string request_host = ExtractHostFromUrl(request_url);
  if (request_host.empty()) return false;
  // Never block requests to the local app pages or localhost.
  if (request_host == "localhost" || request_host == "127.0.0.1") return false;

  std::string page_host = StripWww(ExtractHostFromUrl(page_url));
  std::string req_host_stripped = StripWww(request_host);
  bool third_party = !page_host.empty() &&
                     !IsSubdomainOf(req_host_stripped, page_host) &&
                     !IsSubdomainOf(page_host, req_host_stripped);

  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (allowlist_.count(StripWww(page_host))) return false;
  }

  auto rules_snapshot = rules_.get();
  if (!rules_snapshot) return false;

  auto result = rules_snapshot->Match(request_url, page_host, third_party, type);
  if (result.blocked) {
    if (matched_filter) *matched_filter = result.matched_filter;
    IncrementCounter(StripWww(page_host.empty() ? req_host_stripped : page_host));
    return true;
  }
  return false;
}

bool PrivacyEngine::IsSiteAllowlisted(const std::string& page_host) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return allowlist_.count(StripWww(page_host)) > 0;
}

void PrivacyEngine::AddSiteAllowlist(const std::string& host) {
  std::string h = StripWww(AsciiLower(Trim(host)));
  if (h.empty()) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    allowlist_[h] = "";
  }
  if (db_) {
    auto stmt = db_->Prepare(
        "INSERT INTO filter_state(key, value) VALUES(?, '1') "
        "ON CONFLICT(key) DO UPDATE SET value='1'");
    stmt.Bind(1, "allow_" + h);
    stmt.Step();
  }
}

void PrivacyEngine::RemoveSiteAllowlist(const std::string& host) {
  std::string h = StripWww(AsciiLower(Trim(host)));
  {
    std::lock_guard<std::mutex> lock(mutex_);
    allowlist_.erase(h);
  }
  if (db_) {
    auto stmt = db_->Prepare("DELETE FROM filter_state WHERE key=?");
    stmt.Bind(1, "allow_" + h);
    stmt.Step();
  }
}

std::vector<std::string> PrivacyEngine::SiteAllowlist() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> out;
  for (const auto& [host, v] : allowlist_) out.push_back(host);
  return out;
}

void PrivacyEngine::LoadCountersFromDb() {
  if (!db_) return;
  std::lock_guard<std::mutex> lock(mutex_);
  auto stmt = db_->Prepare("SELECT key, value FROM filter_state WHERE key LIKE 'cnt_%'");
  while (stmt.Step() == 100) {
    std::string key = stmt.ColumnText(0);
    std::string host = key.substr(4);
    // Format: total[:today]
    auto parts = Split(stmt.ColumnText(1), ':');
    HostCounter c;
    if (!parts.empty()) {
      char* end = nullptr;
      c.total = std::strtoll(parts[0].c_str(), &end, 10);
      if (parts.size() > 1) {
        c.today = std::strtoll(parts[1].c_str(), nullptr, 10);
      }
    }
    counters_[host] = c;
  }
}

void PrivacyEngine::PersistCounter(const std::string& host,
                                   const HostCounter& counter) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "INSERT INTO filter_state(key, value) VALUES(?, ?) "
      "ON CONFLICT(key) DO UPDATE SET value=excluded.value");
  stmt.Bind(1, "cnt_" + host);
  stmt.Bind(2, std::to_string(counter.total) + ":" + std::to_string(counter.today));
  stmt.Step();
}

void PrivacyEngine::IncrementCounter(const std::string& host) {
  std::string key = TodayKey();
  std::lock_guard<std::mutex> lock(mutex_);
  if (key != today_key_) {
    today_key_ = key;
    for (auto& [h, c] : counters_) c.today = 0;
  }
  HostCounter& c = counters_[host];
  ++c.total;
  ++c.today;
  // Persist every 25th hit to keep write load low.
  if ((c.total % 25) == 1) {
    PersistCounter(host, c);
  }
}

int64_t PrivacyEngine::TotalBlocked() const {
  std::lock_guard<std::mutex> lock(mutex_);
  int64_t total = 0;
  for (const auto& [host, c] : counters_) total += c.today;
  return total;
}

int64_t PrivacyEngine::BlockedForHost(const std::string& host) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = counters_.find(StripWww(host));
  return it != counters_.end() ? it->second.today : 0;
}

FilterParseStats PrivacyEngine::FilterStats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return rules_ ? rules_->stats() : FilterParseStats();
}

bool PrivacyEngine::HasRules() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return rules_ && rules_->Size() > 0;
}

}  // namespace odr
