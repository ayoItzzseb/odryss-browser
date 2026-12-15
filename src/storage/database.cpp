// ODRYSS - SQLite wrapper implementation. See database.h.
#include "storage/database.h"

#include <cstdio>
#include <mutex>
#include <sqlite3.h>

#include "storage/schema.h"
#include "util/log.h"

namespace odr {

namespace {
const char* ResultName(int code) { return sqlite3_errstr(code); }
}  // namespace

// ---------------------------------------------------------------------------
// Statement
// ---------------------------------------------------------------------------

Statement::Statement(sqlite3* db, sqlite3_stmt* stmt) : db_(db), stmt_(stmt) {}

Statement::~Statement() {
  if (stmt_) {
    sqlite3_finalize(stmt_);
  }
}

Statement::Statement(Statement&& other) noexcept
    : db_(other.db_), stmt_(other.stmt_) {
  other.db_ = nullptr;
  other.stmt_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
  if (this != &other) {
    if (stmt_) sqlite3_finalize(stmt_);
    db_ = other.db_;
    stmt_ = other.stmt_;
    other.db_ = nullptr;
    other.stmt_ = nullptr;
  }
  return *this;
}

bool Statement::Bind(int index, const std::string& value) {
  return sqlite3_bind_text(stmt_, index, value.data(),
                           static_cast<int>(value.size()), SQLITE_TRANSIENT) ==
         SQLITE_OK;
}

bool Statement::Bind(int index, const char* value) {
  return sqlite3_bind_text(stmt_, index, value, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}

bool Statement::Bind(int index, int64_t value) {
  return sqlite3_bind_int64(stmt_, index, value) == SQLITE_OK;
}

bool Statement::Bind(int index, double value) {
  return sqlite3_bind_double(stmt_, index, value) == SQLITE_OK;
}

bool Statement::BindNull(int index) {
  return sqlite3_bind_null(stmt_, index) == SQLITE_OK;
}

int Statement::Step() {
  return stmt_ ? sqlite3_step(stmt_) : SQLITE_ERROR;
}

std::string Statement::ColumnText(int index) const {
  const unsigned char* text = sqlite3_column_text(stmt_, index);
  if (!text) return "";
  return reinterpret_cast<const char*>(text);
}

int64_t Statement::ColumnInt(int index) const {
  return sqlite3_column_int64(stmt_, index);
}

double Statement::ColumnDouble(int index) const {
  return sqlite3_column_double(stmt_, index);
}

bool Statement::ColumnIsNull(int index) const {
  return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
}

bool Statement::Reset() {
  if (!stmt_) return false;
  sqlite3_clear_bindings(stmt_);
  return sqlite3_reset(stmt_) == SQLITE_OK;
}

// ---------------------------------------------------------------------------
// Database
// ---------------------------------------------------------------------------

Database::~Database() {
  Close();
}

void Database::SetError(const std::string& msg) {
  if (db_) {
    last_error_ = msg + ": " + sqlite3_errmsg(db_);
  } else {
    last_error_ = msg;
  }
}

bool Database::SetPragma() {
  // WAL gives good write concurrency; NORMAL sync is safe with WAL.
  const char* pragmas =
      "PRAGMA journal_mode=WAL;"
      "PRAGMA synchronous=NORMAL;"
      "PRAGMA foreign_keys=ON;"
      "PRAGMA busy_timeout=3000;";
  char* err = nullptr;
  if (sqlite3_exec(db_, pragmas, nullptr, nullptr, &err) != SQLITE_OK) {
    SetError(err ? err : "PRAGMA failed");
    sqlite3_free(err);
    return false;
  }
  return true;
}

bool Database::Open(const std::string& path) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_) {
    Close();
  }
  path_ = path;
  int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
  int rc = sqlite3_open_v2(path.c_str(), &db_, flags, nullptr);
  if (rc != SQLITE_OK) {
    last_error_ = path.empty() ? "invalid path" : sqlite3_errstr(rc);
    if (db_) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
    return false;
  }
  if (!SetPragma()) {
    sqlite3_close(db_);
    db_ = nullptr;
    return false;
  }
  return true;
}

void Database::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_) {
    sqlite3_close_v2(db_);
    db_ = nullptr;
  }
}

bool Database::ExecInternal(const char* sql) {
  char* err = nullptr;
  int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &err);
  if (rc != SQLITE_OK) {
    SetError(err ? err : ResultName(rc));
    sqlite3_free(err);
    return false;
  }
  return true;
}

bool Database::Execute(const std::string& sql) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!db_) return false;
  return ExecInternal(sql.c_str());
}

Statement Database::Prepare(const std::string& sql) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!db_) {
    last_error_ = "database not open";
    return Statement();
  }
  sqlite3_stmt* stmt = nullptr;
  int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    SetError(ResultName(rc));
    return Statement();
  }
  return Statement(db_, stmt);
}

std::string Database::QueryText(const std::string& sql, const std::string& fallback) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!db_) return fallback;
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
    SetError(ResultName(sqlite3_errcode(db_)));
    return fallback;
  }
  std::string out = fallback;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    const unsigned char* text = sqlite3_column_text(stmt, 0);
    if (text) out = reinterpret_cast<const char*>(text);
  }
  sqlite3_finalize(stmt);
  return out;
}

int64_t Database::QueryInt(const std::string& sql, int64_t fallback) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!db_) return fallback;
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
    SetError(ResultName(sqlite3_errcode(db_)));
    return fallback;
  }
  int64_t out = fallback;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    out = sqlite3_column_int64(stmt, 0);
  }
  sqlite3_finalize(stmt);
  return out;
}

bool Database::Migrate() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!db_) return false;

  char* err = nullptr;
  if (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, &err) != SQLITE_OK) {
    SetError(err ? err : "begin failed");
    sqlite3_free(err);
    return false;
  }

  int64_t version = 0;
  {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &stmt, nullptr) ==
            SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW) {
      version = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
  }

  bool ok = true;
  if (version < kSchemaVersion) {
    if (version < 1) {
      ok = ExecInternal(kSchemaV1);
    }
    // Future migrations: if (version < 2) { ok = ExecInternal(kSchemaV2); }
    if (ok) {
      char bump[64];
      std::snprintf(bump, sizeof(bump), "PRAGMA user_version=%d;", kSchemaVersion);
      ok = ExecInternal(bump);
    }
  }

  if (ok) {
    sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr);
  } else {
    ODRLOG_ERROR("database migration failed: %s", last_error_.c_str());
    sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
  }
  return ok;
}

}  // namespace odr
