// ODRYSS - Settings service tests.
#include "settings/settings_service.h"

#include "storage/database.h"
#include "tests/unit/test_main.h"

namespace odr {

ODR_TEST(settings_defaults) {
  Database db;
  ODR_EXPECT(db.Open(":memory:"));
  ODR_EXPECT(db.Migrate());
  SettingsService settings(&db);
  ODR_EXPECT(settings.GetBool(SettingsService::kHardwareAccel, false) == true);
  ODR_EXPECT(settings.GetInt(SettingsService::kTabSleepMinutes, 0) == 60);
  ODR_EXPECT(settings.GetString(SettingsService::kDefaultSearch, "") == "google");
}

ODR_TEST(settings_set_values) {
  Database db;
  ODR_EXPECT(db.Open(":memory:"));
  ODR_EXPECT(db.Migrate());
  SettingsService settings(&db);
  settings.SetBool(SettingsService::kTabSleepEnabled, false);
  settings.SetInt(SettingsService::kTabSleepMinutes, 30);
  ODR_EXPECT(settings.GetBool(SettingsService::kTabSleepEnabled, true) == false);
  ODR_EXPECT(settings.GetInt(SettingsService::kTabSleepMinutes, 60) == 30);
}

ODR_TEST(settings_unknown_keys_fall_back) {
  Database db;
  ODR_EXPECT(db.Open(":memory:"));
  SettingsService settings(&db);
  ODR_EXPECT(settings.GetBool("totally.unknown", true) == true);
  ODR_EXPECT(settings.GetString("totally.unknown", "fallback") == "fallback");
}

ODR_TEST(settings_observers_fire) {
  Database db;
  ODR_EXPECT(db.Open(":memory:"));
  SettingsService settings(&db);
  int fired = 0;
  settings.AddObserver([&fired](const std::string& key) {
    if (key == SettingsService::kDefaultSearch) ++fired;
  });
  settings.SetString(SettingsService::kDefaultSearch, "duckduckgo");
  ODR_EXPECT(fired == 1);
  ODR_EXPECT(settings.GetString(SettingsService::kDefaultSearch, "") ==
             "duckduckgo");
}

}  // namespace odr
