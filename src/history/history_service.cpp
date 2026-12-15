// ODRYSS - History service implementation.
#include "history/history_service.h"

#include <ctime>
#include <set>

#include "navigation/url_utils.h"
#include "storage/database.h"

namespace odr {

namespace {

int64_t NowMs() {
  return static_cast<int64_t>(std::time(nullptr)) * 1000;
}

}  // namespace

HistoryService::HistoryService(Database* db) : db_(db) {}

void HistoryService::AddVisit(const std::string& url, const std::string& title) {
  if (!db_ || !enabled) return;
  if (IsInternalUrl(url) || url.empty()) return;
  int64_t now = NowMs();
  auto stmt = db_->Prepare(
      "INSERT INTO history(url, title, visit_count, last_visit_ms) "
      "VALUES(?, ?, 1, ?) "
      "ON CONFLICT(url) DO UPDATE SET "
      "visit_count=visit_count+1, last_visit_ms=excluded.last_visit_ms, "
      "title=CASE WHEN excluded.title != '' THEN excluded.title ELSE history.title END");
  stmt.Bind(1, url);
  stmt.Bind(2, title);
  stmt.Bind(3, now);
  stmt.Step();
}

std::vector<HistoryService::Entry> HistoryService::Search(
    const std::string& query, int limit) {
  std::vector<Entry> out;
  if (!db_) return out;
  std::string like = "%" + query + "%";
  auto stmt = db_->Prepare(
      "SELECT url, title, visit_count, last_visit_ms FROM history "
      "WHERE url LIKE ? OR title LIKE ? ORDER BY last_visit_ms DESC LIMIT ?");
  stmt.Bind(1, like);
  stmt.Bind(2, like);
  stmt.Bind(3, static_cast<int64_t>(limit));
  while (stmt.Step() == 100) {
    Entry e;
    e.url = stmt.ColumnText(0);
    e.title = stmt.ColumnText(1);
    e.visit_count = stmt.ColumnInt(2);
    e.last_visit_ms = stmt.ColumnInt(3);
    out.push_back(e);
  }
  return out;
}

std::vector<HistoryService::Entry> HistoryService::Recent(int limit) {
  std::vector<Entry> out;
  if (!db_) return out;
  auto stmt = db_->Prepare(
      "SELECT url, title, visit_count, last_visit_ms FROM history "
      "ORDER BY last_visit_ms DESC LIMIT ?");
  stmt.Bind(1, static_cast<int64_t>(limit));
  while (stmt.Step() == 100) {
    Entry e;
    e.url = stmt.ColumnText(0);
    e.title = stmt.ColumnText(1);
    e.visit_count = stmt.ColumnInt(2);
    e.last_visit_ms = stmt.ColumnInt(3);
    out.push_back(e);
  }
  return out;
}

std::vector<HistoryService::Entry> HistoryService::TopSites(int limit) {
  std::vector<Entry> out;
  if (!db_) return out;
  // Fetch a generous pool ordered by visits, then keep the best URL per host.
  auto stmt = db_->Prepare(
      "SELECT url, title, visit_count, last_visit_ms FROM history "
      "WHERE url LIKE 'http%' ORDER BY visit_count DESC LIMIT 500");
  std::vector<Entry> pool;
  while (stmt.Step() == 100) {
    Entry e;
    e.url = stmt.ColumnText(0);
    e.title = stmt.ColumnText(1);
    e.visit_count = stmt.ColumnInt(2);
    e.last_visit_ms = stmt.ColumnInt(3);
    pool.push_back(e);
  }
  std::set<std::string> seen_hosts;
  for (const auto& e : pool) {
    std::string host = UrlHost(e.url);
    if (host.empty() || seen_hosts.count(host)) continue;
    seen_hosts.insert(host);
    out.push_back(e);
    if (static_cast<int>(out.size()) >= limit) break;
  }
  return out;
}

bool HistoryService::Remove(const std::string& url) {
  if (!db_) return false;
  auto stmt = db_->Prepare("DELETE FROM history WHERE url=?");
  stmt.Bind(1, url);
  stmt.Step();
  return true;
}

int HistoryService::ClearRange(int64_t window_ms) {
  if (!db_) return 0;
  int64_t now = NowMs();
  if (window_ms <= 0) {
    auto all = db_->Prepare("DELETE FROM history");
    all.Step();
    return static_cast<int>(db_->QueryInt("SELECT changes()"));
  }
  int64_t cutoff = now - window_ms;
  auto stmt = db_->Prepare("DELETE FROM history WHERE last_visit_ms >= ?");
  stmt.Bind(1, cutoff);
  stmt.Step();
  return static_cast<int>(db_->QueryInt("SELECT changes()"));
}

void HistoryService::ApplyRetention(int64_t retention_days) {
  if (!db_ || retention_days <= 0) return;
  int64_t cutoff = NowMs() - retention_days * 86400000LL;
  auto stmt = db_->Prepare("DELETE FROM history WHERE last_visit_ms < ?");
  stmt.Bind(1, cutoff);
  stmt.Step();
}

}  // namespace odr
