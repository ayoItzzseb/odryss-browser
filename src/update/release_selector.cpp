// ODRYSS - Release selection from the GitHub /releases payload.
#include "update/release_selector.h"

#include "update/semver.h"
#include "update/url_guard.h"
#include "util/strings.h"

namespace odr {
namespace update {

namespace {

/// Collects the three assets this updater needs from one release object.
/// Returns false when required assets are missing.
bool CollectAssets(const json::Value* release, const std::string& tag,
                   const UpdateConfig& cfg, SelectedRelease* out) {
  const json::Value* assets = release->Get("assets").get();
  if (!assets || !assets->IsArray()) return false;
  std::string package_name = UpdateConfig::PackageAssetName(tag);
  for (size_t i = 0; i < assets->Size(); ++i) {
    json::ValuePtr a = assets->At(i);
    if (!a || !a->IsObject()) continue;
    std::string name = a->Get("name")->AsString("");
    std::string url = Trim(a->Get("browser_download_url")->AsString(""));
    if (url.empty()) continue;
    if (name == "update-manifest.json") {
      out->manifest_url = url;
    } else if (name == "update-manifest.json.sig") {
      out->signature_url = url;
    } else if (name == package_name) {
      out->package_url = url;
    } else if (name == "checksums.txt") {
      out->checksums_url = url;
    }
  }
  // Every asset is mandatory: without the detached Ed25519 signature the
  // manifest cannot be authenticated, so the release is not offered at all.
  return !out->manifest_url.empty() && !out->signature_url.empty() &&
         !out->package_url.empty() && !out->checksums_url.empty();
}

bool UrlIsAllowed(const std::string& url, const UpdateConfig& cfg) {
  return CheckDownloadUrl(url, cfg.repo_owner, cfg.repo_name) == UrlCheck::kOk;
}

}  // namespace

SelectedRelease SelectRelease(const json::Value* releases_json,
                              Channel channel,
                              const std::string& app_version,
                              const UpdateConfig& cfg) {
  SelectedRelease best;
  if (!releases_json || !releases_json->IsArray()) {
    best.error = "release feed is not a JSON array";
    return best;
  }

  SemVer current;
  if (!SemVer::Parse(app_version, &current)) {
    best.error = "installed version '" + app_version + "' is not parseable";
    return best;
  }

  bool have_best = false;
  for (size_t i = 0; i < releases_json->Size(); ++i) {
    json::ValuePtr rel = releases_json->At(i);
    if (!rel || !rel->IsObject()) continue;
    if (rel->Get("draft")->AsBool(false)) continue;  // not published

    std::string tag = Trim(rel->Get("tag_name")->AsString(""));
    SemVer candidate;
    if (!SemVer::Parse(tag, &candidate)) continue;  // not a version tag
    if (channel == Channel::kStable && candidate.IsPrerelease()) continue;
    // Beta channel accepts both stable and prerelease builds.

    if (SemVer::Compare(candidate, current) <= 0) continue;  // not newer

    SelectedRelease cand;
    cand.tag_name = tag;
    cand.version = candidate.ToString();
    cand.notes = rel->Get("body")->AsString("");
    cand.published_at = Trim(rel->Get("published_at")->AsString(""));
    cand.prerelease = rel->Get("prerelease")->AsBool(false);

    if (!CollectAssets(rel.get(), tag, cfg, &cand)) continue;  // incomplete
    if (!UrlIsAllowed(cand.manifest_url, cfg) ||
        !UrlIsAllowed(cand.signature_url, cfg) ||
        !UrlIsAllowed(cand.package_url, cfg) ||
        (cand.checksums_url.size() &&
         !UrlIsAllowed(cand.checksums_url, cfg))) {
      continue;  // asset URLs failed the allow-list - ignore this release
    }

    if (!have_best) {
      best = cand;
      have_best = true;
      continue;
    }
    SemVer best_ver;
    if (SemVer::Parse(best.version, &best_ver) &&
        SemVer::Compare(candidate, best_ver) > 0) {
      best = cand;
    }
  }

  if (!have_best) {
    best.up_to_date = true;
    best.found = false;
    return best;
  }
  best.found = true;
  best.up_to_date = false;
  return best;
}

}  // namespace update
}  // namespace odr
