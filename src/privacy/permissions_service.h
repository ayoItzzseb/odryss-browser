// ODRYSS - Site permission management (camera, microphone, location,
// notifications, etc.) with persistent allow/deny per origin and a prompt
// queue surfaced in the chrome UI.
#ifndef ODRYSS_PRIVACY_PERMISSIONS_SERVICE_H_
#define ODRYSS_PRIVACY_PERMISSIONS_SERVICE_H_

#include <functional>
#include <map>
#include <string>

namespace odr {

class Database;

/// Permission values stored in the permissions table.
enum class PermissionValue { kAsk = 0, kAllow = 1, kDeny = 2 };

class PermissionsService {
 public:
  // Canonical permission names surfaced to the UI.
  static constexpr const char* kCamera = "camera";
  static constexpr const char* kMicrophone = "microphone";
  static constexpr const char* kGeolocation = "geolocation";
  static constexpr const char* kNotifications = "notifications";
  static constexpr const char* kClipboardRead = "clipboard_read";
  static constexpr const char* kMidi = "midi";
  static constexpr const char* kPointerLock = "pointer_lock";

  static const char* const* KnownPermissions();

  explicit PermissionsService(Database* db);

  PermissionValue Get(const std::string& origin, const std::string& permission);
  void Set(const std::string& origin, const std::string& permission,
           PermissionValue value);
  void Reset(const std::string& origin, const std::string& permission);
  void ResetAll();

  /// origin -> {permission -> value} dump for the settings page.
  std::map<std::string, std::map<std::string, int>> All() const;

 private:
  Database* db_;
};

}  // namespace odr

#endif  // ODRYSS_PRIVACY_PERMISSIONS_SERVICE_H_
