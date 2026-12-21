// ODRYSS - Telegram embedded navigation policy tests.
#include "cef/telegram_policy.h"

#include "tests/unit/test_main.h"

namespace odr {

ODR_TEST(telegram_service_url_allowlist) {
  ODR_EXPECT(IsTelegramServiceUrl("https://web.telegram.org/a/"));
  ODR_EXPECT(IsTelegramServiceUrl("https://telegram.org/"));
  ODR_EXPECT(IsTelegramServiceUrl("https://t.me/example"));
  ODR_EXPECT(IsTelegramServiceUrl("https://telegram.me/example"));
  ODR_EXPECT(IsTelegramServiceUrl("https://web.telegram.org:443/a/"));
  ODR_EXPECT(!IsTelegramServiceUrl("http://web.telegram.org/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://telegram.org.evil.example/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://eviltelegram.org/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://telegram.org@evil.example/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://user@web.telegram.org/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://web.telegram.org:444/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://web.telegram.org:80/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://web.telegram.org%2eevil.example/"));
  ODR_EXPECT(!IsTelegramServiceUrl("https://web.telegram.org\\@evil.example/"));
  ODR_EXPECT(!IsTelegramServiceUrl("javascript:alert(1)"));
}

ODR_TEST(telegram_navigation_policy) {
  ODR_EXPECT(DecideTelegramNavigation("https://web.telegram.org/k/", false,
                                      false) ==
             TelegramNavigationAction::kAllowInPanel);
  ODR_EXPECT(DecideTelegramNavigation("https://example.org/", true, false) ==
             TelegramNavigationAction::kOpenExternalTab);
  ODR_EXPECT(DecideTelegramNavigation("http://example.org/", true, false) ==
             TelegramNavigationAction::kOpenExternalTab);
  ODR_EXPECT(DecideTelegramNavigation("https://example.org/", false, false) ==
             TelegramNavigationAction::kBlock);
  ODR_EXPECT(DecideTelegramNavigation("https://example.org/", true, true) ==
             TelegramNavigationAction::kBlock);
  ODR_EXPECT(DecideTelegramNavigation("mailto:user@example.org", true, false) ==
             TelegramNavigationAction::kBlock);
  ODR_EXPECT(DecideTelegramNavigation("file:///etc/passwd", true, false) ==
             TelegramNavigationAction::kBlock);
}

ODR_TEST(external_web_url_validation) {
  ODR_EXPECT(IsExternalWebUrl("https://example.org/path?q=1"));
  ODR_EXPECT(IsExternalWebUrl("http://127.0.0.1:8000/"));
  ODR_EXPECT(!IsExternalWebUrl("//example.org/path"));
  ODR_EXPECT(!IsExternalWebUrl("data:text/html,hello"));
  ODR_EXPECT(!IsExternalWebUrl("https://"));
  ODR_EXPECT(!IsExternalWebUrl("https://example.org/a b"));
}

}  // namespace odr
