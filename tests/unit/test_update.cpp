// ODRYSS - Unit tests for the updater's platform-neutral logic:
// semver parsing/comparison, download URL allow-list, manifest validation,
// release selection (stable/beta channels).
#include "tests/unit/test_main.h"

#include "update/release_selector.h"
#include "update/semver.h"
#include "update/update_config.h"
#include "update/update_manifest.h"
#include "update/url_guard.h"
#include "util/json.h"
#include "util/strings.h"

namespace odr {
namespace update {
namespace {

UpdateConfig TestCfg() {
  UpdateConfig cfg;
  cfg.repo_owner = "ayoItzzseb";
  cfg.repo_name = "ODRYSS";
  return cfg;
}

// ---------------- semver ----------------

ODR_TEST(SemverParseBasic) {
  SemVer v;
  ODR_EXPECT(SemVer::Parse("1.2.3", &v));
  ODR_EXPECT(v.major == 1 && v.minor == 2 && v.patch == 3);
  ODR_EXPECT(!v.IsPrerelease());
  ODR_EXPECT(SemVer::Parse("v1.2.3", &v));
  ODR_EXPECT(v.major == 1);
  ODR_EXPECT(SemVer::Parse("  1.2.3  ", &v));
  ODR_EXPECT(v.patch == 3);
}

ODR_TEST(SemverParsePrerelease) {
  SemVer v;
  ODR_EXPECT(SemVer::Parse("1.2.3-beta.2", &v));
  ODR_EXPECT(v.IsPrerelease());
  ODR_EXPECT(v.prerelease == "beta.2");
  ODR_EXPECT(SemVer::Parse("0.9.3-rc.1", &v));
  ODR_EXPECT(v.IsPrerelease());
}

ODR_TEST(SemverParseRejectsGarbage) {
  SemVer v;
  ODR_EXPECT(!SemVer::Parse("", &v));
  ODR_EXPECT(!SemVer::Parse("1.2", &v));
  ODR_EXPECT(!SemVer::Parse("1.2.3.4", &v));
  ODR_EXPECT(!SemVer::Parse("1.2.x", &v));
  ODR_EXPECT(!SemVer::Parse("version 1.2.3", &v));
  ODR_EXPECT(!SemVer::Parse("1.2.3-", &v));
  ODR_EXPECT(!SemVer::Parse("abc", &v));
}

ODR_TEST(SemverOrdering) {
  SemVer a, b;
  ODR_EXPECT(SemVer::Parse("1.0.0", &a) && SemVer::Parse("1.0.1", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);
  ODR_EXPECT(SemVer::Parse("2.0.0", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);
  ODR_EXPECT(SemVer::Parse("1.0.0", &a) && SemVer::Parse("1.0.0", &b));
  ODR_EXPECT(SemVer::Compare(a, b) == 0);

  // Release > prerelease of the same core version.
  ODR_EXPECT(SemVer::Parse("1.0.0", &a) && SemVer::Parse("1.0.0-beta", &b));
  ODR_EXPECT(SemVer::Compare(a, b) > 0);
  // Prerelease identifier ordering.
  ODR_EXPECT(SemVer::Parse("1.0.0-alpha", &a) &&
             SemVer::Parse("1.0.0-beta", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);
  ODR_EXPECT(SemVer::Parse("1.0.0-beta.1", &a) &&
             SemVer::Parse("1.0.0-beta.2", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);
  ODR_EXPECT(SemVer::Parse("1.0.0-beta.2", &a) &&
             SemVer::Parse("1.0.0-beta.10", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);  // numeric, not lexicographic
  ODR_EXPECT(SemVer::Parse("1.0.0-1", &a) && SemVer::Parse("1.0.0-alpha", &b));
  ODR_EXPECT(SemVer::Compare(a, b) < 0);  // numeric < alphanumeric
}

// ---------------- url guard ----------------

ODR_TEST(UrlGuardAcceptsOfficialAssets) {
  ODR_EXPECT(CheckDownloadUrl(
                 "https://github.com/ayoItzzseb/ODRYSS/releases/download/"
                 "v0.9.3/odryss-windows-x64-v0.9.3.zip",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kOk);
  ODR_EXPECT(CheckDownloadUrl(
                 "https://objects.githubusercontent.com/abc/def?sig=xyz",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kOk);
  ODR_EXPECT(CheckDownloadUrl(
                 "https://release-assets.githubusercontent.com/x?token=y",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kOk);
}

ODR_TEST(UrlGuardRejectsUnofficialTargets) {
  // Plain http.
  ODR_EXPECT(CheckDownloadUrl(
                 "http://github.com/ayoItzzseb/ODRYSS/releases/download/v1/a.zip",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kNotHttps);
  // Wrong host.
  ODR_EXPECT(CheckDownloadUrl("https://evil.example.com/update.zip",
                              "ayoItzzseb", "ODRYSS") == UrlCheck::kBadHost);
  // Lookalike host.
  ODR_EXPECT(CheckDownloadUrl(
                 "https://github.com.evil.example.com/a.zip", "ayoItzzseb",
                 "ODRYSS") == UrlCheck::kBadHost);
  // Right host, outside the configured repo.
  ODR_EXPECT(CheckDownloadUrl(
                 "https://github.com/other/ODRYSS/releases/download/v1/a.zip",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kOutsideRepo);
  ODR_EXPECT(CheckDownloadUrl("https://github.com/ayoItzzseb/ODRYSS/x.zip",
                              "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kOutsideRepo);
  // Userinfo injection.
  ODR_EXPECT(CheckDownloadUrl(
                 "https://user:pass@github.com/ayoItzzseb/ODRYSS/releases/"
                 "download/v1/a.zip",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kMalformed);
  // Non-default port.
  ODR_EXPECT(CheckDownloadUrl(
                 "https://github.com:8443/ayoItzzseb/ODRYSS/releases/download/"
                 "v1/a.zip",
                 "ayoItzzseb", "ODRYSS") == UrlCheck::kMalformed);
  // Garbage + control characters.
  ODR_EXPECT(CheckDownloadUrl("not a url", "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kMalformed);
  std::string ctrl = "https://github.com/ayoItzzseb/ODRYSS/releases/a\x01.zip";
  ODR_EXPECT(CheckDownloadUrl(ctrl, "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kMalformed);
  ODR_EXPECT(CheckDownloadUrl(std::string(3000, 'x'), "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kTooLong);
}

// ---------------- manifest ----------------

ODR_TEST(ManifestAcceptsValidStable) {
  const std::string json =
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"minimumUpdaterVersion\":\"0.9.3\","
      "\"releaseNotes\":\"Fixes.\",\"publishedAt\":\"2026-12-09T12:00:00Z\","
      "\"installerUrl\":\"https://github.com/ayoItzzseb/ODRYSS/releases/"
      "download/v1.0.1/odryss-windows-x64-v1.0.1.zip\","
      "\"installerSha256\":\"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934"
      "ca495991b7852b855\",\"mandatory\":false}";
  UpdateManifest m;
  ODR_EXPECT(UpdateManifest::ParseAndValidate(json, "0.9.3", Channel::kStable,
                                              TestCfg(), &m));
  ODR_EXPECT(m.version == "1.0.1");
  ODR_EXPECT(m.mandatory == false);
}

ODR_TEST(ManifestRejectsInvalid) {
  const std::string good_url =
      "https://github.com/ayoItzzseb/ODRYSS/releases/download/v1.0.1/pkg.zip";
  const std::string sha =
      "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

  // Wrong product.
  UpdateManifest m;
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"OTHER\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));
  ODR_EXPECT(m.error.find("product") != std::string::npos);

  // Not newer.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"0.9.3\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"0.9.2\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));

  // Channel mismatch (stable manifest while on beta).
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kBeta, TestCfg(), &m));

  // Wrong platform.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"linux-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));

  // Unofficial download URL.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\","
      "\"installerUrl\":\"https://evil.example.com/pkg.zip\","
      "\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));

  // Broken checksum shape.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"publishedAt\":\"t\",\"installerUrl\":\"" +
          good_url + "\",\"installerSha256\":\"deadbeef\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));

  // Updater too old.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate(
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\",\"channel\":\"stable\","
      "\"platform\":\"windows-x64\",\"minimumUpdaterVersion\":\"99.0.0\","
      "\"publishedAt\":\"t\",\"installerUrl\":\"" + good_url +
          "\",\"installerSha256\":\"" + sha + "\"}",
      "0.9.3", Channel::kStable, TestCfg(), &m));

  // Malformed JSON.
  ODR_EXPECT(!UpdateManifest::ParseAndValidate("not json{", "0.9.3",
                                               Channel::kStable, TestCfg(), &m));
}

ODR_TEST(ManifestShaShapes) {
  ODR_EXPECT(UpdateManifest::LooksLikeSha256Hex(
      "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855"));
  ODR_EXPECT(!UpdateManifest::LooksLikeSha256Hex(""));
  ODR_EXPECT(!UpdateManifest::LooksLikeSha256Hex("abc"));
  ODR_EXPECT(!UpdateManifest::LooksLikeSha256Hex(
      "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"));
}

// ---------------- release selector ----------------

json::ValuePtr MakeRelease(const std::string& tag, bool prerelease,
                           const std::string& notes) {
  auto rel = json::Value::Object();
  rel->Set("tag_name", json::MakeString(tag));
  rel->Set("draft", json::MakeBool(false));
  rel->Set("prerelease", json::MakeBool(prerelease));
  rel->Set("body", json::MakeString(notes));
  rel->Set("published_at", json::MakeString("2026-12-09T00:00:00Z"));
  auto assets = json::Value::Array();
  auto mk = [&assets, &tag](const std::string& name) {
    auto a = json::Value::Object();
    a->Set("name", json::MakeString(name));
    a->Set("browser_download_url",
           json::MakeString("https://github.com/ayoItzzseb/ODRYSS/releases/"
                            "download/" + tag + "/" + name));
    assets->Push(a);
  };
  mk("odryss-windows-x64-" + tag + ".zip");
  mk("update-manifest.json");
  mk("checksums.txt");
  rel->Set("assets", assets);
  return rel;
}

json::ValuePtr MakeFeed() {
  auto arr = json::Value::Array();
  arr->Push(MakeRelease("v1.0.0", false, "stable 1.0.0"));
  arr->Push(MakeRelease("v1.1.0-beta.1", true, "beta note"));
  arr->Push(MakeRelease("v0.5.0", false, "old"));
  auto draft = MakeRelease("v9.9.9", false, "never visible");
  draft->Set("draft", json::MakeBool(true));
  arr->Push(draft);
  return arr;
}

ODR_TEST(SelectorStableIgnoresPrereleasesAndDrafts) {
  auto feed = MakeFeed();
  SelectedRelease sel =
      SelectRelease(feed.get(), Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(sel.found);
  ODR_EXPECT(sel.version == "1.0.0");
  ODR_EXPECT(sel.tag_name == "v1.0.0");
  ODR_EXPECT(sel.notes == "stable 1.0.0");
  ODR_EXPECT(!sel.package_url.empty());
  ODR_EXPECT(sel.package_url.find("github.com/ayoItzzseb/ODRYSS/") !=
             std::string::npos);
}

ODR_TEST(SelectorBetaOffersPrereleases) {
  auto feed = MakeFeed();
  SelectedRelease sel =
      SelectRelease(feed.get(), Channel::kBeta, "0.9.3", TestCfg());
  ODR_EXPECT(sel.found);
  ODR_EXPECT(sel.version == "1.1.0-beta.1");
  ODR_EXPECT(sel.prerelease);
  ODR_EXPECT(sel.notes == "beta note");
}

ODR_TEST(SelectorUpToDateAndGarbage) {
  auto feed = MakeFeed();
  // Same version installed -> nothing newer.
  SelectedRelease sel =
      SelectRelease(feed.get(), Channel::kStable, "1.0.0", TestCfg());
  ODR_EXPECT(!sel.found);
  ODR_EXPECT(sel.up_to_date);
  ODR_EXPECT(sel.error.empty());

  // Installed version newer than everything.
  SelectedRelease newer =
      SelectRelease(feed.get(), Channel::kStable, "2.0.0", TestCfg());
  ODR_EXPECT(!newer.found && newer.up_to_date);

  // Not an array.
  auto not_array = json::Value::Object();
  SelectedRelease bad =
      SelectRelease(not_array.get(), Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(!bad.found && !bad.error.empty());

  // Null input.
  SelectedRelease nul = SelectRelease(nullptr, Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(!nul.found && !nul.error.empty());
}

ODR_TEST(SelectorSkipsReleasesWithoutRequiredAssets) {
  auto arr = json::Value::Array();
  auto rel = json::Value::Object();
  rel->Set("tag_name", json::MakeString("v3.0.0"));
  rel->Set("draft", json::MakeBool(false));
  rel->Set("prerelease", json::MakeBool(false));
  rel->Set("body", json::MakeString(""));
  rel->Set("published_at", json::MakeString("2026-12-09T00:00:00Z"));
  auto assets = json::Value::Array();
  auto a = json::Value::Object();
  a->Set("name", json::MakeString("some-random-file.txt"));
  a->Set("browser_download_url", json::MakeString(
      "https://github.com/ayoItzzseb/ODRYSS/releases/download/v3.0.0/x.txt"));
  assets->Push(a);
  rel->Set("assets", assets);
  arr->Push(rel);

  SelectedRelease sel =
      SelectRelease(arr.get(), Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(!sel.found);
  ODR_EXPECT(sel.up_to_date);  // nothing usable -> not an error
}

ODR_TEST(SelectorPicksHighestAmongMany) {
  auto arr = json::Value::Array();
  arr->Push(MakeRelease("v1.2.0", false, ""));
  arr->Push(MakeRelease("v1.10.0", false, ""));  // 1.10 > 1.2 numerically
  arr->Push(MakeRelease("v1.9.0", false, ""));
  SelectedRelease sel =
      SelectRelease(arr.get(), Channel::kStable, "1.0.0", TestCfg());
  ODR_EXPECT(sel.found);
  ODR_EXPECT(sel.version == "1.10.0");
}

ODR_TEST(ConfigDefaultsAndOverrides) {
  UpdateConfig cfg = TestCfg();
  ODR_EXPECT(cfg.RepoSlug() == "ayoItzzseb/ODRYSS");
  ODR_EXPECT(cfg.ApiBase() == "https://api.github.com/repos/ayoItzzseb/ODRYSS");
  // The shipped default is the official update channel (the GitHub repo this
  // project is published to); TestCfg above overrides it on purpose.
  ODR_EXPECT(UpdateConfig{}.RepoSlug() == "ayoItzzseb/odryss-browser");
  ODR_EXPECT(StartsWith(cfg.ReleasesApiUrl(), cfg.ApiBase()));
  ODR_EXPECT(UpdateConfig::PackageAssetName("v1.2.3") ==
             "odryss-windows-x64-v1.2.3.zip");
  Channel ch;
  ODR_EXPECT(ChannelFromName("stable", &ch) && ch == Channel::kStable);
  ODR_EXPECT(ChannelFromName("Beta", &ch) && ch == Channel::kBeta);
  ODR_EXPECT(!ChannelFromName("nightly", &ch));
}

}  // namespace
}  // namespace update
}  // namespace odr
