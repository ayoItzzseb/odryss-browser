// ODRYSS - Telegram panel navigation policy (CEF-free).
#ifndef ODRYSS_CEF_TELEGRAM_POLICY_H_
#define ODRYSS_CEF_TELEGRAM_POLICY_H_

#include <string>

namespace odr {

enum class TelegramNavigationAction {
  kAllowInPanel,
  kOpenExternalTab,
  kBlock,
};

/// True for HTTPS URLs hosted by Telegram's approved web-client domains.
bool IsTelegramServiceUrl(const std::string& url);

/// Decide how a Telegram panel's top-level navigation is handled. Redirects
/// away from Telegram are blocked; only explicit user gestures may externalize
/// HTTP(S) destinations into a normal ODRYSS tab.
TelegramNavigationAction DecideTelegramNavigation(const std::string& url,
                                                   bool user_gesture,
                                                   bool is_redirect);

/// True only for absolute HTTP(S) URLs suitable for a normal web tab.
bool IsExternalWebUrl(const std::string& url);

}  // namespace odr

#endif  // ODRYSS_CEF_TELEGRAM_POLICY_H_
