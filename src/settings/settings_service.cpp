// ODRYSS - Settings service implementation.
#include "settings/settings_service.h"

#include <cstdlib>

#include "storage/database.h"

namespace odr {

const std::map<std::string, std::string>& SettingsService::Defaults() {
  static const std::map<std::string, std::string> defaults = {
      {kTheme, "dark"},
      {kAccent, "orange"},
      {kDensity, "normal"},
      {kShowBookmarkBar, "0"},
      {kStartBackground, "default"},
      {kAnimations, "1"},

      {kHardwareAccel, "1"},
      {kTabSleepEnabled, "1"},
      {kTabSleepMinutes, "60"},
      {kBackgroundThrottling, "1"},

      {kTrackingProtection, "1"},
      {kAdblockEnabled, "1"},
      {kThirdPartyCookies, "0"},
      {kHistoryEnabled, "1"},
      {kHistoryRetentionDays, "90"},
      {kTelegramNotifications, "0"},
      {kTelegramCamera, "0"},
      {kTelegramMicrophone, "0"},
      {kSignalCliPath, ""},

      {kDefaultSearch, "google"},
      {kSearchSuggestions, "1"},

      {kDownloadDir, ""},  // Empty = OS Downloads folder.
      {kDownloadAskWhere, "0"},
      {kDownloadNotifications, "1"},

      {kRestoreSession, "1"},
      {kHomePage, "odrss://start"},

      {kUpdatesAutoCheck, "1"},
      {kUpdatesAutoDownload, "0"},
      {kUpdatesNotify, "1"},
      {kUpdatesChannel, "stable"},

      {kLastVersion, ""},
  };
  return defaults;
}

SettingsService::SettingsService(Database* db) : db_(db) {
  if (!db_) return;
  auto stmt = db_->Prepare("SELECT key, value FROM settings");
  while (stmt.Step() == 100 /* SQLITE_ROW */) {
    cache_[stmt.ColumnText(0)] = stmt.ColumnText(1);
  }
}

std::string SettingsService::GetRaw(const std::string& key,
                                    const std::string& fallback) const {
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second;
  auto d = Defaults().find(key);
  if (d != Defaults().end()) return d->second;
  return fallback;
}

bool SettingsService::GetBool(const char* key, bool fallback) const {
  std::string v = GetRaw(key, fallback ? "1" : "0");
  if (v == "1" || v == "true") return true;
  if (v == "0" || v == "false") return false;
  return fallback;
}

int SettingsService::GetInt(const char* key, int fallback) const {
  std::string v = GetRaw(key, std::to_string(fallback));
  char* end = nullptr;
  long parsed = std::strtol(v.c_str(), &end, 10);
  if (end && *end == '\0' && end != v.c_str()) return static_cast<int>(parsed);
  return fallback;
}

std::string SettingsService::GetString(const char* key,
                                       const std::string& fallback) const {
  return GetRaw(key, fallback);
}

void SettingsService::SetRaw(const std::string& key, const std::string& value) {
  cache_[key] = value;
  if (db_) {
    auto stmt = db_->Prepare(
        "INSERT INTO settings(key, value) VALUES(?, ?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    stmt.Bind(1, key);
    stmt.Bind(2, value);
    stmt.Step();
  }
  for (const auto& obs : observers_) {
    obs(key);
  }
}

void SettingsService::SetBool(const char* key, bool value) {
  SetRaw(key, value ? "1" : "0");
}

void SettingsService::SetInt(const char* key, int value) {
  SetRaw(key, std::to_string(value));
}

void SettingsService::SetString(const char* key, const std::string& value) {
  SetRaw(key, value);
}

std::map<std::string, std::string> SettingsService::GetAll() const {
  std::map<std::string, std::string> out;
  for (const auto& d : Defaults()) {
    auto it = cache_.find(d.first);
    out[d.first] = it != cache_.end() ? it->second : d.second;
  }
  return out;
}

}  // namespace odr
