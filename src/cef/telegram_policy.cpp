// ODRYSS - Telegram panel navigation policy.
#include "cef/telegram_policy.h"

#include <algorithm>
#include <cctype>

#include "navigation/url_utils.h"

namespace odr {
namespace {

std::string LowerAscii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value;
}

bool HasScheme(const std::string& url, const char* scheme) {
  const std::string lower = LowerAscii(url);
  const std::string prefix = std::string(scheme) + "://";
  return lower.compare(0, prefix.size(), prefix) == 0;
}

bool IsTelegramAuthority(const std::string& url) {
  constexpr char kPrefix[] = "https://";
  const size_t authority_start = sizeof(kPrefix) - 1;
  const size_t authority_end = url.find_first_of("/?#", authority_start);
  std::string authority = url.substr(
      authority_start, authority_end == std::string::npos
                           ? std::string::npos
                           : authority_end - authority_start);
  if (authority.empty() || authority.find('@') != std::string::npos ||
      authority.find('\\') != std::string::npos ||
      authority.find('%') != std::string::npos) {
    return false;
  }

  const size_t colon = authority.find(':');
  if (colon != std::string::npos) {
    if (authority.find(':', colon + 1) != std::string::npos ||
        authority.substr(colon + 1) != "443") {
      return false;
    }
    authority.resize(colon);
  }
  if (authority.empty()) return false;
  const std::string host = LowerAscii(authority);
  return host == "telegram.org" || HostMatchesSuffix(host, "telegram.org") ||
         host == "t.me" || host == "telegram.me" ||
         HostMatchesSuffix(host, "telegram.me");
}

}  // namespace

bool IsTelegramServiceUrl(const std::string& url) {
  if (!HasScheme(url, "https")) return false;
  return IsTelegramAuthority(url);
}

bool IsExternalWebUrl(const std::string& url) {
  if ((!HasScheme(url, "https") && !HasScheme(url, "http")) ||
      UrlHost(url).empty()) {
    return false;
  }
  return std::none_of(url.begin(), url.end(), [](unsigned char c) {
    return std::isspace(c) || c < 0x20;
  });
}

TelegramNavigationAction DecideTelegramNavigation(const std::string& url,
                                                   bool user_gesture,
                                                   bool is_redirect) {
  if (IsTelegramServiceUrl(url)) return TelegramNavigationAction::kAllowInPanel;
  if (!is_redirect && user_gesture && IsExternalWebUrl(url))
    return TelegramNavigationAction::kOpenExternalTab;
  return TelegramNavigationAction::kBlock;
}

}  // namespace odr
