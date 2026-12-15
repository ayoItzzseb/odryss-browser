// ODRYSS - Download URL allow-list for the updater.
//
// Security-critical: every URL the updater downloads from (release metadata
// aside, which only comes from the configured api.github.com endpoint) must
// pass CheckDownloadUrl. The allow-list is:
//   * https only, no userinfo, standard port;
//   * host github.com AND path under /<owner>/<repo>/releases/download/;
//   * or one of GitHub's release-asset CDN hosts (signed URLs handed out by
//     github.com itself for the same repository's assets).
// No other scheme, host or path is accepted - release metadata cannot make
// the updater fetch arbitrary locations.
#ifndef ODRYSS_UPDATE_URL_GUARD_H_
#define ODRYSS_UPDATE_URL_GUARD_H_

#include <string>

namespace odr {
namespace update {

enum class UrlCheck {
  kOk = 0,
  kNotHttps,
  kBadHost,
  kOutsideRepo,
  kMalformed,
  kTooLong,
};

const char* UrlCheckText(UrlCheck r);

UrlCheck CheckDownloadUrl(const std::string& url, const std::string& owner,
                          const std::string& repo);

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_URL_GUARD_H_
