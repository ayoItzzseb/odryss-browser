// ODRYSS - Ed25519 signatures for update manifests.
//
// The updater must be able to prove that a manifest was produced by the
// project's signing key and not by anyone who can push to the repository.
// Ed25519 is used because it is compact (32-byte keys, 64-byte signatures),
// deterministic and has no provider/OpenSSL dependency: the primitive is the
// public-domain TweetNaCl implementation vendored in third_party/tweetnacl.
//
// Trust model:
//   * the PUBLIC key is compiled into the browser (update_key.h);
//   * the PRIVATE key never leaves the machine that cuts releases (CI gets it
//     from the ODRYSS_SIGNING_KEY secret);
//   * a manifest whose detached signature does not verify is rejected before
//     a single byte is downloaded.
//
// Formats:
//   * key files are text: comment lines start with '#', the value lives on a
//     line "secret-hex: <128 hex chars>" or "public-hex: <64 hex chars>";
//   * the signature asset (update-manifest.json.sig) is text with optional
//     '#' comments and exactly one base64 line holding the 64-byte signature;
//   * the signed bytes are the manifest file EXACTLY as published (UTF-8).
#ifndef ODRYSS_UPDATE_ED25519_H_
#define ODRYSS_UPDATE_ED25519_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace odr {
namespace update {

constexpr size_t kEd25519PublicKeyBytes = 32;
constexpr size_t kEd25519SecretKeyBytes = 64;
constexpr size_t kEd25519SeedBytes = 32;
constexpr size_t kEd25519SignatureBytes = 64;

struct Ed25519KeyPair {
  std::string public_hex;   // 64 hex chars
  std::string secret_hex;   // 128 hex chars (32-byte seed + 32-byte public key)
};

/// Generates a fresh key pair from the OS CSPRNG.
bool Ed25519Keygen(Ed25519KeyPair* out, std::string* error);

/// Deterministic key pair from a 32-byte seed (test vectors, reproducible
/// keys). |seed| must be exactly kEd25519SeedBytes long.
bool Ed25519KeyPairFromSeed(const std::vector<uint8_t>& seed,
                            Ed25519KeyPair* out, std::string* error);

/// Signs |message|; |secret| must be kEd25519SecretKeyBytes.
bool Ed25519Sign(const std::string& message,
                 const std::vector<uint8_t>& secret,
                 std::vector<uint8_t>* signature, std::string* error);

/// Verifies a detached signature over |message|.
bool Ed25519Verify(const std::string& message,
                   const std::vector<uint8_t>& signature,
                   const std::vector<uint8_t>& public_key);

// ----- encoding helpers -----

std::string HexEncode(const uint8_t* data, size_t len);
std::string HexEncode(const std::vector<uint8_t>& data);
bool HexDecode(const std::string& hex, std::vector<uint8_t>* out);

std::string Base64Encode(const uint8_t* data, size_t len);
std::string Base64Encode(const std::vector<uint8_t>& data);
/// Tolerates whitespace between characters; rejects invalid lengths.
bool Base64Decode(const std::string& text, std::vector<uint8_t>* out);

// ----- files -----

/// Parses a key file. Returns false and fills |error| on a missing/duplicated
/// or malformed value.
bool ParseKeyFile(const std::string& text, const std::string& field,
                  std::vector<uint8_t>* out, std::string* error);

/// Serializes a key file for |field| ("secret-hex" / "public-hex").
std::string FormatKeyFile(const std::string& field,
                          const std::vector<uint8_t>& key,
                          const std::string& comment);

/// Parses the signature asset: '#' comments and blank lines are ignored, all
/// other lines are joined, and the result must decode to exactly 64 bytes.
bool ParseSignatureAsset(const std::string& text, std::vector<uint8_t>* sig,
                         std::string* error);

/// End-to-end check used by the updater: parses the signature asset and
/// verifies it over the exact manifest bytes.
bool VerifyManifestSignature(const std::string& manifest_text,
                             const std::string& signature_asset,
                             const std::vector<uint8_t>& public_key,
                             std::string* error);

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_ED25519_H_
