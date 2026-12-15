// ODRYSS - Update manifest parsing and validation. See update_manifest.h.
#include "update/update_manifest.h"

#include "update/semver.h"
#include "update/url_guard.h"
#include "util/json.h"
#include "util/strings.h"

namespace odr {
namespace update {

namespace {

std::string Fail(UpdateManifest* out, const std::string& why) {
  out->error = why;
  return std::string();
}

}  // namespace

bool UpdateManifest::LooksLikeSha256Hex(const std::string& hex_in) {
  std::string hex = AsciiLower(Trim(hex_in));
  if (hex.size() != 64) return false;
  for (char c : hex) {
    bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!ok) return false;
  }
  return true;
}

bool UpdateManifest::ParseAndValidate(const std::string& json_text,
                                      const std::string& app_version,
                                      Channel channel, const UpdateConfig& cfg,
                                      UpdateManifest* out) {
  if (!out) return false;
  out->error.clear();

  json::ValuePtr root = json::Value::Parse(json_text);
  if (!root || !root->IsObject()) {
    Fail(out, "update manifest is not a valid JSON object");
    return false;
  }

  // Reject absurd payloads early (a real manifest is < 64 KB).
  if (json_text.size() > 256 * 1024) {
    Fail(out, "update manifest is unexpectedly large");
    return false;
  }

  out->product = root->Get("product")->AsString("");
  out->version = Trim(root->Get("version")->AsString(""));
  out->channel = AsciiLower(Trim(root->Get("channel")->AsString("")));
  out->platform = Trim(root->Get("platform")->AsString(""));
  out->minimum_updater_version =
      Trim(root->Get("minimumUpdaterVersion")->AsString(""));
  out->release_notes = root->Get("releaseNotes")->AsString("");
  out->published_at = Trim(root->Get("publishedAt")->AsString(""));
  out->installer_url = Trim(root->Get("installerUrl")->AsString(""));
  out->installer_sha256 =
      AsciiLower(Trim(root->Get("installerSha256")->AsString("")));
  out->mandatory = root->Get("mandatory")->AsBool(false);

  if (out->product != "ODRYSS") {
    Fail(out, "manifest product mismatch (expected ODRYSS)");
    return false;
  }

  SemVer parsed;
  if (!SemVer::Parse(out->version, &parsed)) {
    Fail(out, "manifest version '" + out->version + "' is not a valid version");
    return false;
  }

  Channel manifest_channel;
  if (!ChannelFromName(out->channel, &manifest_channel) ||
      manifest_channel != channel) {
    Fail(out, "manifest channel '" + out->channel +
                  "' does not match the configured channel");
    return false;
  }

  if (out->platform != "windows-x64") {
    Fail(out, "manifest platform '" + out->platform +
                  "' is not supported by this installation");
    return false;
  }

  SemVer current;
  if (!SemVer::Parse(app_version, &current)) {
    Fail(out, "installed version '" + app_version + "' is not parseable");
    return false;
  }
  if (SemVer::Compare(parsed, current) <= 0) {
    Fail(out, "manifest version " + out->version +
                  " is not newer than the installed " + app_version);
    return false;
  }

  if (!out->minimum_updater_version.empty()) {
    SemVer min_upd;
    if (!SemVer::Parse(out->minimum_updater_version, &min_upd)) {
      Fail(out, "manifest minimumUpdaterVersion is malformed");
      return false;
    }
    if (SemVer::Compare(current, min_upd) < 0) {
      Fail(out, "this ODRYSS version (" + app_version +
                    ") is too old to apply this update; update manually from " +
                    cfg.ReleasesPageUrl());
      return false;
    }
  }

  if (out->published_at.empty()) {
    Fail(out, "manifest publishedAt is missing");
    return false;
  }

  if (CheckDownloadUrl(out->installer_url, cfg.repo_owner, cfg.repo_name) !=
      UrlCheck::kOk) {
    Fail(out, std::string("manifest download URL rejected: ") +
                  UrlCheckText(
                      CheckDownloadUrl(out->installer_url, cfg.repo_owner,
                                       cfg.repo_name)));
    return false;
  }

  if (!LooksLikeSha256Hex(out->installer_sha256)) {
    Fail(out, "manifest installerSha256 is not a valid SHA-256 checksum");
    return false;
  }

  return true;
}

}  // namespace update
}  // namespace odr
