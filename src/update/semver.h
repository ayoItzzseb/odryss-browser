// ODRYSS - Semantic version parsing/comparison for the updater.
//
// Subset of semver 2.0.0 that GitHub release tags need:
//   1.2.3 / v1.2.3 / 1.2.3-beta / 1.2.3-beta.2 / 1.2.3-rc.1
// Comparison follows semver precedence (release > any prerelease;
// prerelease identifiers compare numerically when both numeric).
// Platform-neutral: also compiled into the unit tests.
#ifndef ODRYSS_UPDATE_SEMVER_H_
#define ODRYSS_UPDATE_SEMVER_H_

#include <string>

namespace odr {
namespace update {

struct SemVer {
  int major = 0;
  int minor = 0;
  int patch = 0;
  std::string prerelease;  // "" for stable releases, e.g. "beta.2"

  /// Parses "v1.2.3", "1.2.3-beta.2". Returns false on malformed input.
  static bool Parse(const std::string& text, SemVer* out);

  /// <0 when a<b, 0 when equal, >0 when a>b (semver precedence).
  static int Compare(const SemVer& a, const SemVer& b);

  std::string ToString() const;
  bool IsPrerelease() const { return !prerelease.empty(); }
};

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_SEMVER_H_
