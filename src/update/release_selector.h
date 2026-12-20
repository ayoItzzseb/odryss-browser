// ODRYSS - Selects the correct release for a channel from the GitHub
// /releases payload.
//
// Input: the parsed JSON array returned by
//   https://api.github.com/repos/<owner>/<repo>/releases
// (public, unauthenticated; drafts are never present there for outsiders).
//
// Channel rules:
//   stable : only full releases (no prerelease flag), tag "v<semver>".
//   beta   : prereleases AND full releases; the highest version wins.
// A release is only offered when it carries the expected assets
// (update-manifest.json, update-manifest.json.sig, the windows-x64 zip,
// checksums.txt). A release without a signature asset is ignored.
#ifndef ODRYSS_UPDATE_RELEASE_SELECTOR_H_
#define ODRYSS_UPDATE_RELEASE_SELECTOR_H_

#include <string>

#include "update/update_config.h"
#include "util/json.h"

namespace odr {
namespace update {

struct SelectedRelease {
  bool found = false;            // a newer release was selected
  bool up_to_date = false;       // feed parsed fine, nothing newer
  std::string error;             // feed could not be used at all

  std::string tag_name;
  std::string version;
  std::string notes;
  std::string published_at;
  bool prerelease = false;

  std::string manifest_url;      // update-manifest.json asset
  std::string signature_url;     // update-manifest.json.sig asset (Ed25519)
  std::string package_url;       // odryss-windows-x64-<tag>.zip asset
  std::string checksums_url;     // checksums.txt asset
};

/// |channel| decides prerelease filtering. Tag format is strict:
/// "v" + semver; stable tags must not carry a prerelease suffix.
SelectedRelease SelectRelease(const json::Value* releases_json,
                              Channel channel,
                              const std::string& app_version,
                              const UpdateConfig& cfg);

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_RELEASE_SELECTOR_H_
