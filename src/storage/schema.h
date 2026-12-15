// ODRYSS - SQLite database schema (versioned via PRAGMA user_version).
#ifndef ODRYSS_STORAGE_SCHEMA_H_
#define ODRYSS_STORAGE_SCHEMA_H_

namespace odr {

inline constexpr int kSchemaVersion = 1;

// All timestamps are milliseconds since the Unix epoch (UTC).

inline constexpr const char* kSchemaV1 = R"SQL(
CREATE TABLE IF NOT EXISTS settings (
  key   TEXT PRIMARY KEY,
  value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS bookmarks (
  id         INTEGER PRIMARY KEY AUTOINCREMENT,
  type       INTEGER NOT NULL DEFAULT 1,  -- 0 = folder, 1 = url
  parent_id  INTEGER,                     -- NULL = root
  title      TEXT NOT NULL DEFAULT '',
  url        TEXT NOT NULL DEFAULT '',
  position   INTEGER NOT NULL DEFAULT 0,
  created_ms INTEGER NOT NULL,
  updated_ms INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_bookmarks_parent ON bookmarks(parent_id);

CREATE TABLE IF NOT EXISTS history (
  id            INTEGER PRIMARY KEY AUTOINCREMENT,
  url           TEXT NOT NULL,
  title         TEXT NOT NULL DEFAULT '',
  visit_count   INTEGER NOT NULL DEFAULT 1,
  last_visit_ms INTEGER NOT NULL
);
CREATE UNIQUE INDEX IF NOT EXISTS idx_history_url ON history(url);
CREATE INDEX IF NOT EXISTS idx_history_visit ON history(last_visit_ms);

CREATE TABLE IF NOT EXISTS favicons (
  host       TEXT PRIMARY KEY,
  path       TEXT NOT NULL,
  updated_ms INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS downloads (
  id           INTEGER PRIMARY KEY AUTOINCREMENT,
  guid         TEXT NOT NULL DEFAULT '',
  url          TEXT NOT NULL,
  target_path  TEXT NOT NULL,
  total_bytes  INTEGER NOT NULL DEFAULT -1,
  received_bytes INTEGER NOT NULL DEFAULT 0,
  state        INTEGER NOT NULL DEFAULT 0,  -- 0 in progress,1 done,2 canceled,3 failed
  mime         TEXT NOT NULL DEFAULT '',
  started_ms   INTEGER NOT NULL,
  completed_ms INTEGER
);

CREATE TABLE IF NOT EXISTS session_tabs (
  window_slot INTEGER NOT NULL,
  position    INTEGER NOT NULL,
  tab_id      INTEGER NOT NULL,
  url         TEXT NOT NULL,
  title       TEXT NOT NULL DEFAULT '',
  pinned      INTEGER NOT NULL DEFAULT 0,
  active      INTEGER NOT NULL DEFAULT 0,
  is_private  INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_session_slot ON session_tabs(window_slot, position);

CREATE TABLE IF NOT EXISTS permissions (
  origin     TEXT NOT NULL,
  permission TEXT NOT NULL,
  value      INTEGER NOT NULL,  -- 0 ask, 1 allow, 2 deny
  PRIMARY KEY (origin, permission)
);

CREATE TABLE IF NOT EXISTS extensions (
  id                TEXT PRIMARY KEY,
  path              TEXT NOT NULL,
  name              TEXT NOT NULL DEFAULT '',
  version           TEXT NOT NULL DEFAULT '',
  manifest_version  INTEGER NOT NULL DEFAULT 3,
  enabled           INTEGER NOT NULL DEFAULT 1,
  permissions_json  TEXT NOT NULL DEFAULT '[]',
  error             TEXT NOT NULL DEFAULT '',
  added_ms          INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS filter_state (
  key   TEXT PRIMARY KEY,   -- e.g. 'easylist_rules', 'blocked_2026-12-09'
  value TEXT NOT NULL
);
)SQL";

}  // namespace odr

#endif  // ODRYSS_STORAGE_SCHEMA_H_
