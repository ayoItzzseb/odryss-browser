// ODRYSS - Central update-source configuration.
//
// The GitHub repository that acts as the official update channel lives in
// exactly one place: UpdateConfig. Change repo_owner/repo_name here (or set
// ODRYSS_UPDATE_REPO=owner/name) - no other file needs to change.
//
// Security invariants encoded here:
//   * only https is used;
//   * no credentials are embedded or accepted;
//   * downloads are restricted to the official repository's release assets.
#ifndef ODRYSS_UPDATE_UPDATE_CONFIG_H_
#define ODRYSS_UPDATE_UPDATE_CONFIG_H_

#include <string>

namespace odr {
namespace update {

enum class Channel { kStable = 0, kBeta = 1 };

const char* ChannelName(Channel c);            // "stable" / "beta"
bool ChannelFromName(const std::string& name, Channel* out);

struct UpdateConfig {
  std::string repo_owner = "ayoItzzseb";
  std::string repo_name = "odryss-browser";
  // Override for tests/staging; must start with https://api.github.com/ when
  // set (never a personal proxy without the same path layout).
  std::string api_base_override;

  static UpdateConfig FromEnvironment();

  /// True when ODRYSS_UPDATE_TEST=1. Developer switch that lets the updater
  /// talk to a loopback test server (plain http on 127.0.0.1) and accept a
  /// throwaway signing key (ODRYSS_UPDATE_PUBKEY). Never set in production.
  static bool TestMode();

  std::string RepoSlug() const { return repo_owner + "/" + repo_name; }
  std::string ApiBase() const;
  /// GET .../releases?per_page=30 - public, unauthenticated.
  std::string ReleasesApiUrl() const;
  /// Human-readable releases page (shown in the UI as a fallback link).
  std::string ReleasesPageUrl() const;

  /// The expected filename of the Windows x64 package asset for a tag.
  static std::string PackageAssetName(const std::string& tag_name);
};

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_UPDATE_CONFIG_H_
