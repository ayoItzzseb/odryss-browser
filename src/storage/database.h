// ODRYSS - Thin RAII wrapper around the SQLite C API.
#ifndef ODRYSS_STORAGE_DATABASE_H_
#define ODRYSS_STORAGE_DATABASE_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace odr {

/// A single prepared statement. Lifetime must not outlive Database.
class Statement {
 public:
  Statement() = default;
  Statement(sqlite3* db, sqlite3_stmt* stmt);
  ~Statement();
  Statement(Statement&& other) noexcept;
  Statement& operator=(Statement&& other) noexcept;
  Statement(const Statement&) = delete;
  Statement& operator=(const Statement&) = delete;

  bool Bind(int index, const std::string& value);
  bool Bind(int index, const char* value);
  bool Bind(int index, int64_t value);
  bool Bind(int index, double value);
  bool BindNull(int index);

  /// Returns SQLITE_ROW / SQLITE_DONE / error code.
  int Step();

  std::string ColumnText(int index) const;
  int64_t ColumnInt(int index) const;
  double ColumnDouble(int index) const;
  bool ColumnIsNull(int index) const;

  /// sqlite3_reset + clear bindings so the statement can run again.
  bool Reset();

 private:
  sqlite3* db_ = nullptr;
  sqlite3_stmt* stmt_ = nullptr;
};

/// Thread-safe (serialized) SQLite handle with WAL mode enabled.
class Database {
 public:
  Database() = default;
  ~Database();

  Database(const Database&) = delete;
  Database& operator=(const Database&) = delete;

  bool Open(const std::string& path);
  void Close();
  bool IsOpen() const { return db_ != nullptr; }
  const std::string& last_error() const { return last_error_; }

  /// Runs DDL/DML directly. Returns false on error.
  bool Execute(const std::string& sql);

  /// Prepares a statement. Check IsOpen/valid via Statement::Step errors.
  Statement Prepare(const std::string& sql);

  /// Executes a scalar query helper for single-row lookups.
  std::string QueryText(const std::string& sql, const std::string& fallback = "");
  int64_t QueryInt(const std::string& sql, int64_t fallback = 0);

  /// Schema migration. Creates or upgrades the database in place.
  bool Migrate();

 private:
  void SetError(const std::string& msg);
  bool ExecInternal(const char* sql);
  bool SetPragma();

  sqlite3* db_ = nullptr;
  std::mutex mutex_;
  std::string last_error_;
  std::string path_;
};

}  // namespace odr

#endif  // ODRYSS_STORAGE_DATABASE_H_
