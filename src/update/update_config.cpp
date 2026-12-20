// ODRYSS - Central update-source configuration. See update_config.h.
#include "update/update_config.h"

#include <cstdlib>

#include "util/strings.h"

namespace odr {
namespace update {

const char* ChannelName(Channel c) {
  return c == Channel::kBeta ? "beta" : "stable";
}

bool ChannelFromName(const std::string& name, Channel* out) {
  std::string n = AsciiLower(Trim(name));
  if (n == "stable") { *out = Channel::kStable; return true; }
  if (n == "beta")   { *out = Channel::kBeta;   return true; }
  return false;
}

UpdateConfig UpdateConfig::FromEnvironment() {
  UpdateConfig cfg;
  // ODRYSS_UPDATE_REPO=owner/name override (documented in docs/AUTO_UPDATER.md).
  const char* slug = std::getenv("ODRYSS_UPDATE_REPO");
  if (slug && *slug) {
    std::string s(slug);
    size_t slash = s.find('/');
    if (slash != std::string::npos && slash > 0 && slash + 1 < s.size()) {
      cfg.repo_owner = s.substr(0, slash);
      cfg.repo_name = s.substr(slash + 1);
    }
  }
  // Test mode only: point the API at a local loopback server that serves the
  // same JSON shape as GitHub's /releases endpoint.
  if (TestMode()) {
    const char* base = std::getenv("ODRYSS_UPDATE_API_BASE");
    if (base && *base) {
      std::string b(base);
      while (!b.empty() && b.back() == '/') b.pop_back();
      bool loopback = b.rfind("http://127.0.0.1:", 0) == 0 ||
                      b.rfind("http://localhost:", 0) == 0;
      bool https = b.rfind("https://", 0) == 0;
      if (loopback || https) cfg.api_base_override = b;
    }
  }
  return cfg;
}

bool UpdateConfig::TestMode() {
  const char* v = std::getenv("ODRYSS_UPDATE_TEST");
  return v && *v && std::string(v) != "0";
}

std::string UpdateConfig::ApiBase() const {
  if (!api_base_override.empty()) return api_base_override;
  return "https://api.github.com/repos/" + RepoSlug();
}

std::string UpdateConfig::ReleasesApiUrl() const {
  return ApiBase() + "/releases?per_page=30";
}

std::string UpdateConfig::ReleasesPageUrl() const {
  return "https://github.com/" + RepoSlug() + "/releases";
}

std::string UpdateConfig::PackageAssetName(const std::string& tag_name) {
  return "odryss-windows-x64-" + tag_name + ".zip";
}

}  // namespace update
}  // namespace odr
