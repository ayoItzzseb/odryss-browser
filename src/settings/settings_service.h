// ODRYSS - Typed settings service.
//
// Settings are persisted as string values in the settings table, exposed
// through typed accessors with defaults. Every Set() writes through to disk
// and notifies observers (bridge pushes the change to open pages).
#ifndef ODRYSS_SETTINGS_SETTINGS_SERVICE_H_
#define ODRYSS_SETTINGS_SETTINGS_SERVICE_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace odr {

class Database;

class SettingsService {
 public:
  explicit SettingsService(Database* db);

  // Key names (kept as strings so the UI can address them directly).
  static constexpr const char* kTheme = "appearance.theme";
  static constexpr const char* kAccent = "appearance.accent";
  static constexpr const char* kDensity = "appearance.density";
  static constexpr const char* kShowBookmarkBar = "appearance.show_bookmark_bar";
  static constexpr const char* kStartBackground = "appearance.start_background";
  static constexpr const char* kAnimations = "appearance.animations";

  static constexpr const char* kHardwareAccel = "performance.hardware_accel";
  static constexpr const char* kTabSleepEnabled = "performance.tab_sleep_enabled";
  static constexpr const char* kTabSleepMinutes = "performance.tab_sleep_minutes";
  static constexpr const char* kBackgroundThrottling =
      "performance.background_throttling";

  static constexpr const char* kTrackingProtection = "privacy.tracking_protection";
  static constexpr const char* kAdblockEnabled = "privacy.adblock_enabled";
  static constexpr const char* kThirdPartyCookies =
      "privacy.block_third_party_cookies";
  static constexpr const char* kHistoryEnabled = "privacy.history_enabled";
  static constexpr const char* kHistoryRetentionDays = "privacy.history_retention_days";
  static constexpr const char* kTelegramNotifications = "apps.telegram.notifications";
  static constexpr const char* kTelegramCamera = "apps.telegram.camera";
  static constexpr const char* kTelegramMicrophone = "apps.telegram.microphone";
  static constexpr const char* kSignalCliPath = "apps.signal.executable";

  static constexpr const char* kDefaultSearch = "search.default_engine";
  static constexpr const char* kSearchSuggestions = "search.suggestions";

  static constexpr const char* kDownloadDir = "downloads.directory";
  static constexpr const char* kDownloadAskWhere = "downloads.ask_where";
  static constexpr const char* kDownloadNotifications =
      "downloads.notifications";

  static constexpr const char* kRestoreSession = "session.restore";
  static constexpr const char* kHomePage = "general.home_page";

  static constexpr const char* kUpdatesAutoCheck = "updates.auto_check";
  static constexpr const char* kUpdatesAutoDownload = "updates.auto_download";
  static constexpr const char* kUpdatesNotify = "updates.notify";
  static constexpr const char* kUpdatesChannel = "updates.channel";

  static constexpr const char* kLastVersion = "internal.last_version";

  // Typed getters with defaults.
  bool GetBool(const char* key, bool fallback) const;
  int GetInt(const char* key, int fallback) const;
  std::string GetString(const char* key, const std::string& fallback) const;

  // Typed setters; write-through + observer notification.
  void SetBool(const char* key, bool value);
  void SetInt(const char* key, int value);
  void SetString(const char* key, const std::string& value);

  /// All settings as key/value strings (for the settings page).
  std::map<std::string, std::string> GetAll() const;

  /// Raw map of configured defaults, used by tests and reset.
  static const std::map<std::string, std::string>& Defaults();

  using Observer = std::function<void(const std::string& key)>;
  void AddObserver(Observer observer) { observers_.push_back(std::move(observer)); }

 private:
  std::string GetRaw(const std::string& key, const std::string& fallback) const;
  void SetRaw(const std::string& key, const std::string& value);

  Database* db_;
  std::map<std::string, std::string> cache_;
  std::vector<Observer> observers_;
};

}  // namespace odr

#endif  // ODRYSS_SETTINGS_SETTINGS_SERVICE_H_
