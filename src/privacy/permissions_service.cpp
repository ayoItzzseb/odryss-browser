// ODRYSS - Permissions service implementation.
#include "privacy/permissions_service.h"

#include "storage/database.h"

namespace odr {

const char* const* PermissionsService::KnownPermissions() {
  static const char* const perms[] = {
      kCamera, kMicrophone, kGeolocation, kNotifications,
      kClipboardRead, kMidi, kPointerLock,
  };
  return perms;
}

PermissionsService::PermissionsService(Database* db) : db_(db) {}

PermissionValue PermissionsService::Get(const std::string& origin,
                                        const std::string& permission) {
  if (!db_) return PermissionValue::kAsk;
  auto stmt = db_->Prepare(
      "SELECT value FROM permissions WHERE origin=? AND permission=?");
  stmt.Bind(1, origin);
  stmt.Bind(2, permission);
  if (stmt.Step() == 100) {
    int v = static_cast<int>(stmt.ColumnInt(0));
    if (v == 1) return PermissionValue::kAllow;
    if (v == 2) return PermissionValue::kDeny;
  }
  return PermissionValue::kAsk;
}

void PermissionsService::Set(const std::string& origin,
                             const std::string& permission,
                             PermissionValue value) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "INSERT INTO permissions(origin, permission, value) VALUES(?,?,?) "
      "ON CONFLICT(origin, permission) DO UPDATE SET value=excluded.value");
  stmt.Bind(1, origin);
  stmt.Bind(2, permission);
  stmt.Bind(3, static_cast<int64_t>(value));
  stmt.Step();
}

void PermissionsService::Reset(const std::string& origin,
                               const std::string& permission) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "DELETE FROM permissions WHERE origin=? AND permission=?");
  stmt.Bind(1, origin);
  stmt.Bind(2, permission);
  stmt.Step();
}

void PermissionsService::ResetAll() {
  if (!db_) return;
  db_->Execute("DELETE FROM permissions");
}

std::map<std::string, std::map<std::string, int>> PermissionsService::All()
    const {
  std::map<std::string, std::map<std::string, int>> out;
  if (!db_) return out;
  auto stmt = db_->Prepare("SELECT origin, permission, value FROM permissions");
  while (stmt.Step() == 100) {
    out[stmt.ColumnText(0)][stmt.ColumnText(1)] = static_cast<int>(stmt.ColumnInt(2));
  }
  return out;
}

}  // namespace odr
