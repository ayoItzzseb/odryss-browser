// ODRYSS - Ed25519 signatures. See ed25519.h.
#include "update/ed25519.h"

#include <cstring>

extern "C" {
#include "tweetnacl.h"
// ODRYSS addition at the end of tweetnacl.c: deterministic pubkey derivation.
int odryss_ed25519_pubkey_from_seed(unsigned char* pk,
                                    const unsigned char* seed);
}

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#else
#include <stdio.h>
#endif

namespace odr {
namespace update {

namespace {

// Small local helpers: the crypto library is also linked into the standalone
// signing tool, so it must not depend on the rest of the browser.
std::string Trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return std::string();
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start <= text.size()) {
    size_t nl = text.find('\n', start);
    if (nl == std::string::npos) {
      lines.push_back(text.substr(start));
      break;
    }
    lines.push_back(text.substr(start, nl - start));
    start = nl + 1;
  }
  return lines;
}

// TweetNaCl calls this from crypto_sign_keypair / crypto_box_keypair. It is
// compiled as C, so the definition must keep C linkage.
extern "C" void randombytes(unsigned char* out, unsigned long long len) {
  if (!out || len == 0) return;
#ifdef _WIN32
  if (NT_SUCCESS(BCryptGenRandom(nullptr, out, static_cast<ULONG>(len),
                                 BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
    return;
  }
  // Extremely unlikely; fall back to a process-unique mix rather than zeros.
  LARGE_INTEGER counter;
  QueryPerformanceCounter(&counter);
  unsigned long long state = static_cast<unsigned long long>(counter.QuadPart) ^
                             (static_cast<unsigned long long>(GetCurrentProcessId())
                              << 32) ^
                             GetTickCount64();
  for (unsigned long long i = 0; i < len; ++i) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    out[i] = static_cast<unsigned char>(state >> 33);
  }
#else
  FILE* f = fopen("/dev/urandom", "rb");
  if (f) {
    size_t got = fread(out, 1, static_cast<size_t>(len), f);
    fclose(f);
    if (got == len) return;
  }
  for (unsigned long long i = 0; i < len; ++i) {
    out[i] = static_cast<unsigned char>(i * 167 + 13);
  }
#endif
}

std::string TrimLine(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return std::string();
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

}  // namespace

// ---------------------------------------------------------------------------
// Key generation / signing
// ---------------------------------------------------------------------------

bool Ed25519Keygen(Ed25519KeyPair* out, std::string* error) {
  if (!out) {
    if (error) *error = "no output key pair";
    return false;
  }
  unsigned char pk[crypto_sign_PUBLICKEYBYTES];
  unsigned char sk[crypto_sign_SECRETKEYBYTES];
  if (crypto_sign_keypair(pk, sk) != 0) {
    if (error) *error = "key generation failed";
    return false;
  }
  out->public_hex = HexEncode(pk, sizeof(pk));
  out->secret_hex = HexEncode(sk, sizeof(sk));
  return true;
}

bool Ed25519KeyPairFromSeed(const std::vector<uint8_t>& seed,
                            Ed25519KeyPair* out, std::string* error) {
  if (!out) {
    if (error) *error = "no output key pair";
    return false;
  }
  if (seed.size() != kEd25519SeedBytes) {
    if (error) *error = "seed must be 32 bytes";
    return false;
  }
  // Exactly TweetNaCl's crypto_sign_keypair, with the OS CSPRNG replaced by
  // the caller's seed: sk = seed(32) || public key(32). The Edwards-base
  // scalar multiplication must be done with TweetNaCl's own scalarbase/pack
  // (Montgomery crypto_scalarmult_base encodes a different coordinate), so
  // the vendored C file exposes this one small helper.
  unsigned char pk[crypto_sign_PUBLICKEYBYTES];
  unsigned char sk[crypto_sign_SECRETKEYBYTES];
  if (odryss_ed25519_pubkey_from_seed(pk, seed.data()) != 0) {
    if (error) *error = "public key derivation failed";
    return false;
  }
  std::memcpy(sk, seed.data(), kEd25519SeedBytes);
  std::memcpy(sk + kEd25519SeedBytes, pk, kEd25519PublicKeyBytes);
  out->public_hex = HexEncode(pk, sizeof(pk));
  out->secret_hex = HexEncode(sk, sizeof(sk));
  return true;
}

bool Ed25519Sign(const std::string& message,
                 const std::vector<uint8_t>& secret,
                 std::vector<uint8_t>* signature, std::string* error) {
  if (!signature) {
    if (error) *error = "no output signature buffer";
    return false;
  }
  if (secret.size() != kEd25519SecretKeyBytes) {
    if (error) *error = "secret key must be 64 bytes";
    return false;
  }
  std::vector<uint8_t> sm(message.size() + kEd25519SignatureBytes);
  unsigned long long sm_len = 0;
  if (crypto_sign(sm.data(), &sm_len,
                  reinterpret_cast<const unsigned char*>(message.data()),
                  static_cast<unsigned long long>(message.size()),
                  secret.data()) != 0) {
    if (error) *error = "signing failed";
    return false;
  }
  if (sm_len != message.size() + kEd25519SignatureBytes) {
    if (error) *error = "unexpected signature length";
    return false;
  }
  signature->assign(sm.begin(), sm.begin() + kEd25519SignatureBytes);
  return true;
}

bool Ed25519Verify(const std::string& message,
                   const std::vector<uint8_t>& signature,
                   const std::vector<uint8_t>& public_key) {
  if (signature.size() != kEd25519SignatureBytes) return false;
  if (public_key.size() != kEd25519PublicKeyBytes) return false;
  std::vector<uint8_t> sm(signature);
  sm.insert(sm.end(), message.begin(), message.end());
  // TweetNaCl's crypto_sign_open writes the open message into a buffer that
  // is at least sm.size() bytes long (it copies the signed message over the
  // output before verifying), so give it the full size even for empty input.
  std::vector<uint8_t> out(sm.size());
  unsigned long long out_len = 0;
  if (crypto_sign_open(out.data(), &out_len, sm.data(),
                       static_cast<unsigned long long>(sm.size()),
                       public_key.data()) != 0) {
    return false;
  }
  return out_len == message.size() &&
         (message.empty() ||
          std::memcmp(out.data(), message.data(), message.size()) == 0);
}

// ---------------------------------------------------------------------------
// Encoding helpers
// ---------------------------------------------------------------------------

std::string HexEncode(const uint8_t* data, size_t len) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0xF]);
    out.push_back(kHex[data[i] & 0xF]);
  }
  return out;
}

std::string HexEncode(const std::vector<uint8_t>& data) {
  return HexEncode(data.data(), data.size());
}

bool HexDecode(const std::string& hex_in, std::vector<uint8_t>* out) {
  if (!out) return false;
  std::string hex = Trim(hex_in);
  if (hex.size() % 2 != 0) return false;
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::vector<uint8_t> bytes;
  bytes.reserve(hex.size() / 2);
  for (size_t i = 0; i < hex.size(); i += 2) {
    int hi = nibble(hex[i]);
    int lo = nibble(hex[i + 1]);
    if (hi < 0 || lo < 0) return false;
    bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
  }
  *out = std::move(bytes);
  return true;
}

std::string Base64Encode(const uint8_t* data, size_t len) {
  static const char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  size_t i = 0;
  for (; i + 2 < len; i += 3) {
    uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                 (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
    out.push_back(kAlphabet[(v >> 18) & 0x3F]);
    out.push_back(kAlphabet[(v >> 12) & 0x3F]);
    out.push_back(kAlphabet[(v >> 6) & 0x3F]);
    out.push_back(kAlphabet[v & 0x3F]);
  }
  if (i < len) {
    uint32_t v = static_cast<uint32_t>(data[i]) << 16;
    bool two = (i + 1 < len);
    if (two) v |= static_cast<uint32_t>(data[i + 1]) << 8;
    out.push_back(kAlphabet[(v >> 18) & 0x3F]);
    out.push_back(kAlphabet[(v >> 12) & 0x3F]);
    out.push_back(two ? kAlphabet[(v >> 6) & 0x3F] : '=');
    out.push_back('=');
  }
  return out;
}

std::string Base64Encode(const std::vector<uint8_t>& data) {
  return Base64Encode(data.data(), data.size());
}

bool Base64Decode(const std::string& text, std::vector<uint8_t>* out) {
  if (!out) return false;
  std::string clean;
  clean.reserve(text.size());
  for (char c : text) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    clean.push_back(c);
  }
  if (clean.empty() || clean.size() % 4 != 0) return false;
  auto value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  std::vector<uint8_t> bytes;
  bytes.reserve((clean.size() / 4) * 3);
  for (size_t i = 0; i < clean.size(); i += 4) {
    int pad = 0;
    int v[4];
    for (int j = 0; j < 4; ++j) {
      char c = clean[i + j];
      if (c == '=') {
        // Padding is only valid at the very end.
        if (i + 4 != clean.size() || j < 2) return false;
        ++pad;
        v[j] = 0;
      } else {
        if (pad > 0) return false;  // data after padding
        v[j] = value(c);
        if (v[j] < 0) return false;
      }
    }
    uint32_t triple = (static_cast<uint32_t>(v[0]) << 18) |
                      (static_cast<uint32_t>(v[1]) << 12) |
                      (static_cast<uint32_t>(v[2]) << 6) |
                      static_cast<uint32_t>(v[3]);
    bytes.push_back(static_cast<uint8_t>((triple >> 16) & 0xFF));
    if (pad < 2) bytes.push_back(static_cast<uint8_t>((triple >> 8) & 0xFF));
    if (pad < 1) bytes.push_back(static_cast<uint8_t>(triple & 0xFF));
  }
  *out = std::move(bytes);
  return true;
}

// ---------------------------------------------------------------------------
// Key files / signature asset
// ---------------------------------------------------------------------------

bool ParseKeyFile(const std::string& text, const std::string& field,
                  std::vector<uint8_t>* out, std::string* error) {
  std::string prefix = field + ":";
  bool found = false;
  std::string value;
  for (const std::string& raw : SplitLines(text)) {
    std::string line = TrimLine(raw);
    if (line.empty() || line[0] == '#') continue;
    if (line.rfind(prefix, 0) != 0) continue;
    if (found) {
      if (error) *error = "key file contains more than one '" + field + "' entry";
      return false;
    }
    found = true;
    value = TrimLine(line.substr(prefix.size()));
  }
  if (!found || value.empty()) {
    if (error) *error = "key file has no '" + field + "' entry";
    return false;
  }
  std::vector<uint8_t> bytes;
  if (!HexDecode(value, &bytes)) {
    if (error) *error = "'" + field + "' is not valid hex";
    return false;
  }
  if (field == "secret-hex" && bytes.size() != kEd25519SecretKeyBytes) {
    if (error) *error = "secret key must be 64 bytes (128 hex chars)";
    return false;
  }
  if (field == "public-hex" && bytes.size() != kEd25519PublicKeyBytes) {
    if (error) *error = "public key must be 32 bytes (64 hex chars)";
    return false;
  }
  *out = std::move(bytes);
  return true;
}

std::string FormatKeyFile(const std::string& field,
                          const std::vector<uint8_t>& key,
                          const std::string& comment) {
  std::string out;
  out += "# " + comment + "\n";
  out += field + ": " + HexEncode(key) + "\n";
  return out;
}

bool ParseSignatureAsset(const std::string& text, std::vector<uint8_t>* sig,
                         std::string* error) {
  if (!sig) {
    if (error) *error = "no signature buffer";
    return false;
  }
  if (text.size() > 4096) {
    if (error) *error = "signature file is unexpectedly large";
    return false;
  }
  std::string payload;
  for (const std::string& raw : SplitLines(text)) {
    std::string line = TrimLine(raw);
    if (line.empty() || line[0] == '#') continue;
    payload += line;
  }
  if (payload.empty()) {
    if (error) *error = "signature file is empty";
    return false;
  }
  std::vector<uint8_t> bytes;
  bool b64_ok = Base64Decode(payload, &bytes);
  if (!b64_ok || bytes.size() != kEd25519SignatureBytes) {
    // Hex is a documented fallback (128 hex chars). Check it BEFORE giving up
    // on a base64 decode that "succeeded" with the wrong length - a hex string
    // is also syntactically valid base64 (96 bytes) and would otherwise be
    // misread as a corrupt base64 signature.
    std::vector<uint8_t> hex_bytes;
    if (payload.size() == kEd25519SignatureBytes * 2 &&
        HexDecode(payload, &hex_bytes)) {
      bytes = std::move(hex_bytes);
    } else if (!b64_ok) {
      if (error) *error = "signature is neither base64 nor hex";
      return false;
    }
  }
  if (bytes.size() != kEd25519SignatureBytes) {
    if (error) *error = "signature must be 64 bytes (got " +
                        std::to_string(bytes.size()) + ")";
    return false;
  }
  *sig = std::move(bytes);
  return true;
}

bool VerifyManifestSignature(const std::string& manifest_text,
                             const std::string& signature_asset,
                             const std::vector<uint8_t>& public_key,
                             std::string* error) {
  std::vector<uint8_t> sig;
  std::string parse_error;
  if (!ParseSignatureAsset(signature_asset, &sig, &parse_error)) {
    if (error) *error = "manifest signature unreadable: " + parse_error;
    return false;
  }
  if (public_key.size() != kEd25519PublicKeyBytes) {
    if (error) *error = "pinned update key is invalid";
    return false;
  }
  if (!Ed25519Verify(manifest_text, sig, public_key)) {
    if (error) {
      *error =
          "manifest signature does not verify against the pinned ODRYSS "
          "release key";
    }
    return false;
  }
  return true;
}

}  // namespace update
}  // namespace odr
