// ODRYSS - The pinned update signing key.
//
// Exactly one Ed25519 public key is trusted to sign update manifests. It is
// compiled into the browser, so a compromised GitHub account (or a stolen
// release token) cannot ship code to existing installations: the attacker
// would also need the private key, which never leaves the release machine.
//
// Rotating the key means shipping a build that carries the new key - the same
// constraint every auto-updater has (and the reason the key is not fetched
// over the network).
#ifndef ODRYSS_UPDATE_UPDATE_KEY_H_
#define ODRYSS_UPDATE_UPDATE_KEY_H_

#include <string>
#include <vector>

namespace odr {
namespace update {

/// Hex form of the key, for status output and documentation.
const char* PinnedUpdateKeyHex();

/// Decodes the trusted public key (32 bytes). In explicit test mode
/// (ODRYSS_UPDATE_TEST=1) the ODRYSS_UPDATE_PUBKEY override is used so the
/// updater can be exercised with a throwaway key.
bool PinnedUpdateKey(std::vector<uint8_t>* out, std::string* error);

}  // namespace update
}  // namespace odr

#endif  // ODRYSS_UPDATE_UPDATE_KEY_H_
