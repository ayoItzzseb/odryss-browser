// ODRYSS - Unit tests for the updater's platform-neutral logic:
// semver parsing/comparison, download URL allow-list, manifest validation,
// release selection (stable/beta channels).
#include "tests/unit/test_main.h"

#include <cstdlib>

#include "update/ed25519.h"
#include "update/release_selector.h"
#include "update/semver.h"
#include "update/update_config.h"
#include "update/update_key.h"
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
  mk("update-manifest.json.sig");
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

ODR_TEST(SelectorRequiresManifestSignature) {
  // Same release as MakeRelease, but the detached signature asset is missing:
  // an unsigned manifest must never be offered.
  auto arr = json::Value::Array();
  auto rel = json::Value::Object();
  rel->Set("tag_name", json::MakeString("v2.0.0"));
  rel->Set("draft", json::MakeBool(false));
  rel->Set("prerelease", json::MakeBool(false));
  rel->Set("body", json::MakeString(""));
  rel->Set("published_at", json::MakeString("2026-12-09T00:00:00Z"));
  auto assets = json::Value::Array();
  auto mk = [&assets](const std::string& name, const std::string& tag) {
    auto a = json::Value::Object();
    a->Set("name", json::MakeString(name));
    a->Set("browser_download_url",
           json::MakeString("https://github.com/ayoItzzseb/ODRYSS/releases/"
                            "download/" + tag + "/" + name));
    assets->Push(a);
  };
  mk("odryss-windows-x64-v2.0.0.zip", "v2.0.0");
  mk("update-manifest.json", "v2.0.0");
  mk("checksums.txt", "v2.0.0");
  rel->Set("assets", assets);
  arr->Push(rel);

  SelectedRelease sel =
      SelectRelease(arr.get(), Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(!sel.found);
  ODR_EXPECT(sel.up_to_date);  // unusable -> silently ignored

  // Adding the signature asset makes the very same release selectable.
  auto sig = json::Value::Object();
  sig->Set("name", json::MakeString("update-manifest.json.sig"));
  sig->Set("browser_download_url",
           json::MakeString("https://github.com/ayoItzzseb/ODRYSS/releases/"
                            "download/v2.0.0/update-manifest.json.sig"));
  assets->Push(sig);
  SelectedRelease ok =
      SelectRelease(arr.get(), Channel::kStable, "0.9.3", TestCfg());
  ODR_EXPECT(ok.found);
  ODR_EXPECT(ok.signature_url.find("update-manifest.json.sig") !=
             std::string::npos);
}

// ---------------- Ed25519 manifest signatures ----------------

// RFC 8032, section 7.1, TEST 1 (empty message).
const char* kRfcSeed =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
const char* kRfcPublic =
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
const char* kRfcSig =
    "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
    "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b";

ODR_TEST(Ed25519Rfc8032Vector) {
  std::vector<uint8_t> seed, sig;
  ODR_EXPECT(HexDecode(kRfcSeed, &seed));
  Ed25519KeyPair keys;
  std::string error;
  ODR_EXPECT(Ed25519KeyPairFromSeed(seed, &keys, &error));
  ODR_EXPECT(keys.public_hex == kRfcPublic);
  ODR_EXPECT(keys.secret_hex == std::string(kRfcSeed) + kRfcPublic);

  std::vector<uint8_t> secret;
  ODR_EXPECT(HexDecode(keys.secret_hex, &secret));
  ODR_EXPECT(Ed25519Sign("", secret, &sig, &error));
  ODR_EXPECT(HexEncode(sig) == kRfcSig);
  std::vector<uint8_t> pub;
  ODR_EXPECT(HexDecode(kRfcPublic, &pub));
  ODR_EXPECT(Ed25519Verify("", sig, pub));
  ODR_EXPECT(!Ed25519Verify("x", sig, pub));
}

ODR_TEST(Ed25519SignVerifyAndRejectTamper) {
  Ed25519KeyPair keys;
  std::string error;
  ODR_EXPECT(Ed25519Keygen(&keys, &error));
  ODR_EXPECT(keys.public_hex.size() == 64);
  ODR_EXPECT(keys.secret_hex.size() == 128);
  std::vector<uint8_t> secret, pub, sig;
  ODR_EXPECT(HexDecode(keys.secret_hex, &secret));
  ODR_EXPECT(HexDecode(keys.public_hex, &pub));

  const std::string manifest =
      "{\"product\":\"ODRYSS\",\"version\":\"1.0.1\"}\n";
  ODR_EXPECT(Ed25519Sign(manifest, secret, &sig, &error));
  ODR_EXPECT(sig.size() == kEd25519SignatureBytes);
  ODR_EXPECT(Ed25519Verify(manifest, sig, pub));

  // One changed byte in the manifest breaks the signature.
  std::string tampered = manifest;
  tampered[20] = '9';
  ODR_EXPECT(!Ed25519Verify(tampered, sig, pub));

  // One changed bit in the signature breaks it.
  std::vector<uint8_t> bad_sig = sig;
  bad_sig[10] ^= 0x01;
  ODR_EXPECT(!Ed25519Verify(manifest, bad_sig, pub));

  // A different key does not verify it.
  Ed25519KeyPair other;
  ODR_EXPECT(Ed25519Keygen(&other, &error));
  std::vector<uint8_t> other_pub;
  ODR_EXPECT(HexDecode(other.public_hex, &other_pub));
  ODR_EXPECT(!Ed25519Verify(manifest, sig, other_pub));

  // Wrong sizes are rejected, not crashed on.
  ODR_EXPECT(!Ed25519Verify(manifest, std::vector<uint8_t>(10, 0), pub));
  ODR_EXPECT(!Ed25519Verify(manifest, sig, std::vector<uint8_t>(10, 0)));
}

ODR_TEST(Ed25519SignatureAssetAndKeyFiles) {
  std::vector<uint8_t> seed, pub;
  ODR_EXPECT(HexDecode(kRfcSeed, &seed));
  ODR_EXPECT(HexDecode(kRfcPublic, &pub));
  Ed25519KeyPair keys;
  std::string error;
  ODR_EXPECT(Ed25519KeyPairFromSeed(seed, &keys, &error));
  std::vector<uint8_t> secret, sig;
  ODR_EXPECT(HexDecode(keys.secret_hex, &secret));
  const std::string manifest = "{\"version\":\"1.0.1\"}\n";
  ODR_EXPECT(Ed25519Sign(manifest, secret, &sig, &error));

  // Key files round-trip through the documented text format.
  std::string secret_text =
      FormatKeyFile("secret-hex", secret, "test private key");
  std::string public_text = FormatKeyFile("public-hex", pub, "test public key");
  std::vector<uint8_t> parsed_secret, parsed_pub;
  ODR_EXPECT(ParseKeyFile(secret_text, "secret-hex", &parsed_secret, &error));
  ODR_EXPECT(ParseKeyFile(public_text, "public-hex", &parsed_pub, &error));
  ODR_EXPECT(parsed_secret == secret);
  ODR_EXPECT(parsed_pub == pub);
  // Wrong field, duplicated entry, wrong length, bad hex.
  ODR_EXPECT(!ParseKeyFile(public_text, "secret-hex", &parsed_secret, &error));
  ODR_EXPECT(!ParseKeyFile(public_text + public_text, "public-hex", &parsed_pub,
                           &error));
  ODR_EXPECT(!ParseKeyFile("public-hex: deadbeef", "public-hex", &parsed_pub,
                           &error));
  ODR_EXPECT(!ParseKeyFile("public-hex: zz", "public-hex", &parsed_pub, &error));

  // Signature asset with comments + base64, and the hex fallback.
  std::string b64_asset =
      "# ODRYSS update manifest signature\n\n" + Base64Encode(sig) + "\n";
  ODR_EXPECT(VerifyManifestSignature(manifest, b64_asset, pub, &error));
  std::string hex_asset =
      "# hex signature\n" + HexEncode(sig) + "\n";
  ODR_EXPECT(VerifyManifestSignature(manifest, hex_asset, pub, &error));

  // Garbage / empty / wrong length are rejected with a readable error.
  error.clear();
  ODR_EXPECT(!VerifyManifestSignature(manifest, "", pub, &error));
  ODR_EXPECT(error.find("signature") != std::string::npos);
  ODR_EXPECT(!VerifyManifestSignature(manifest, "not base64 !!", pub, &error));
  ODR_EXPECT(!VerifyManifestSignature(manifest, Base64Encode(std::vector<uint8_t>(32, 0)),
                                      pub, &error));
  // A tampered asset (valid base64, wrong bytes) fails verification.
  std::vector<uint8_t> other_sig = sig;
  other_sig[0] ^= 0x80;
  ODR_EXPECT(!VerifyManifestSignature(
      manifest, Base64Encode(other_sig), pub, &error));
  ODR_EXPECT(error.find("does not verify") != std::string::npos);
  // Base64 invalid padding.
  std::vector<uint8_t> decoded;
  ODR_EXPECT(!Base64Decode("A===", &decoded));
  ODR_EXPECT(!Base64Decode("AA=A", &decoded));
}

ODR_TEST(PinnedUpdateKeyShape) {
  ODR_EXPECT(HexDecode(PinnedUpdateKeyHex(), nullptr) == false);  // no buffer
  std::vector<uint8_t> key;
  ODR_EXPECT(HexDecode(PinnedUpdateKeyHex(), &key));
  ODR_EXPECT(key.size() == kEd25519PublicKeyBytes);
  std::vector<uint8_t> via_api;
  std::string error;
  ODR_EXPECT(PinnedUpdateKey(&via_api, &error));
  ODR_EXPECT(via_api == key);
}

// ---------------- test mode (ODRYSS_UPDATE_TEST) ----------------

void SetEnvVar(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value ? value : "");
#else
  if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}

ODR_TEST(TestModeAllowsLoopbackOnlyInDev) {
  const std::string loop = "http://127.0.0.1:8080/dl/pkg.zip";
  // Default (production): plain http is always refused, even on loopback.
  ODR_EXPECT(CheckDownloadUrl(loop, "ayoItzzseb", "ODRYSS") ==
             UrlCheck::kNotHttps);
  ODR_EXPECT(!UpdateConfig::TestMode());

  SetEnvVar("ODRYSS_UPDATE_TEST", "1");
  ODR_EXPECT(UpdateConfig::TestMode());
  ODR_EXPECT(CheckDownloadUrl(loop, "ayoItzzseb", "ODRYSS") == UrlCheck::kOk);
  // Loopback on another host name or a non-loopback host is still refused.
  ODR_EXPECT(CheckDownloadUrl("http://example.com:8080/pkg.zip", "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kNotHttps);
  ODR_EXPECT(CheckDownloadUrl("http://127.0.0.1/pkg.zip", "ayoItzzseb",
                              "ODRYSS") == UrlCheck::kNotHttps);

  // API base override only takes effect in test mode and only loopback/http(s).
  SetEnvVar("ODRYSS_UPDATE_API_BASE", "http://127.0.0.1:8080");
  UpdateConfig cfg = UpdateConfig::FromEnvironment();
  ODR_EXPECT(cfg.ApiBase() == "http://127.0.0.1:8080");
  SetEnvVar("ODRYSS_UPDATE_API_BASE", "http://example.com");
  cfg = UpdateConfig::FromEnvironment();
  ODR_EXPECT(cfg.ApiBase().find("api.github.com") != std::string::npos);
  SetEnvVar("ODRYSS_UPDATE_API_BASE", "");
  SetEnvVar("ODRYSS_UPDATE_TEST", "");
  SetEnvVar("ODRYSS_UPDATE_API_BASE", "");
  cfg = UpdateConfig::FromEnvironment();
  ODR_EXPECT(cfg.ApiBase().find("https://api.github.com/") == 0);
  ODR_EXPECT(CheckDownloadUrl(loop, "ayoItzzseb", "ODRYSS") ==
             UrlCheck::kNotHttps);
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
