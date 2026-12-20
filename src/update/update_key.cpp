// ODRYSS - The pinned update signing key. See update_key.h.
#include "update/update_key.h"

#include <cstdlib>

#include "update/ed25519.h"

namespace odr {
namespace update {

namespace {

// Generated with OpenSSL (Ed25519) and cross-checked with the bundled
// signer:  openssl pkey -in odryss-update-signing.pem -pubout -outform DER
// The matching private key lives outside the repository; CI reads it from the
// ODRYSS_SIGNING_KEY secret.
constexpr const char* kPublicKeyHex =
    "decb2a62e5beaf6200328d35fcb08a6ec4d89615f7b2c535e12b64b7bea0f57d";

bool TestModeEnabled() {
  const char* v = std::getenv("ODRYSS_UPDATE_TEST");
  return v && *v && std::string(v) != "0";
}

}  // namespace

const char* PinnedUpdateKeyHex() { return kPublicKeyHex; }

bool PinnedUpdateKey(std::vector<uint8_t>* out, std::string* error) {
  if (!out) {
    if (error) *error = "no output buffer for the update key";
    return false;
  }
  const char* hex = kPublicKeyHex;
  std::string override_hex;
  if (TestModeEnabled()) {
    const char* env = std::getenv("ODRYSS_UPDATE_PUBKEY");
    if (env && *env) {
      override_hex = env;
      hex = override_hex.c_str();
    }
  }
  std::vector<uint8_t> key;
  if (!HexDecode(hex, &key)) {
    if (error) *error = "pinned update key is not valid hex";
    return false;
  }
  if (key.size() != kEd25519PublicKeyBytes) {
    if (error) *error = "pinned update key has the wrong length";
    return false;
  }
  *out = std::move(key);
  return true;
}

}  // namespace update
}  // namespace odr
