// ODRYSS - Browsing history service.
#ifndef ODRYSS_HISTORY_HISTORY_SERVICE_H_
#define ODRYSS_HISTORY_HISTORY_SERVICE_H_

#include <cstdint>
#include <string>
#include <vector>

namespace odr {

class Database;

class HistoryService {
 public:
  struct Entry {
    std::string url;
    std::string title;
    int64_t visit_count = 0;
    int64_t last_visit_ms = 0;
  };

  explicit HistoryService(Database* db);

  /// Records a visit. Ignored for internal odrss:// URLs. Dedupes by URL.
  void AddVisit(const std::string& url, const std::string& title);

  /// Full-text search (title or URL substring), newest first.
  std::vector<Entry> Search(const std::string& query, int limit = 200);

  /// Most recent entries, optionally filtered to hosts (start page tiles).
  std::vector<Entry> Recent(int limit);

  /// Top sites by visit count, one entry per host (start page tiles).
  std::vector<Entry> TopSites(int limit);

  /// Deletes a single entry by URL.
  bool Remove(const std::string& url);

  /// Clears entries newer than |now_ms - window_ms|. Returns rows deleted.
  /// |window_ms| <= 0 clears everything.
  int ClearRange(int64_t window_ms);

  /// Deletes rows older than |retention_days|. Called at startup.
  void ApplyRetention(int64_t retention_days);

  /// True when history recording is disabled entirely (managed by settings).
  bool enabled = true;

 private:
  Database* db_;
};

}  // namespace odr

#endif  // ODRYSS_HISTORY_HISTORY_SERVICE_H_
