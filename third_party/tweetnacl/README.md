# TweetNaCl (vendored)

Public-domain cryptography library used **only** for the Ed25519 signatures that
authenticate ODRYSS update manifests (see `src/update/ed25519.*`).

- Upstream: <https://tweetnacl.cr.yp.to/> — TweetNaCl-20140427 (`tweetnacl.c`,
  `tweetnacl.h`).
- Authors: Daniel J. Bernstein, Bernard van Gastel, Wesley Janssen,
  Tanja Lange, Peter Schwabe.
- License: **public domain** (the upstream page states: "TweetNaCl is in the
  public domain, and is meant to be used by anyone for any purpose."). There is
  no license file upstream; this note is the attribution.

## Provenance

| File | SHA-256 |
| --- | --- |
| `tweetnacl.h` | `43f29ad721d9927b747b0100ab4160c119e7bb180c7c98a66e4bf79d31244287` |
| `tweetnacl.c` | `7259c936e3e66960a4e7c0c96426a556d3b6529c395073d8479fb34be105bf39` |

These are the hashes of the vendored copies (i.e. after the two local changes
below). The upstream `tweetnacl.c` differs only by those two edits.

## Local changes (both in `tweetnacl.c`)

1. `typedef uint32_t u32;` instead of `unsigned long` — the original assumes a
   32-bit `unsigned long`, which is wrong on LP64 platforms (Linux x86_64).
2. One added function, `odryss_ed25519_pubkey_from_seed()`, at the end of the
   file: the deterministic public-key derivation already inside
   `crypto_sign_keypair()` with the seed supplied by the caller, so keys created
   by `odryss_sign keygen` interoperate with RFC 8032 / OpenSSL keys.

No other behaviour is modified. ODRYSS only links the `crypto_sign` / SHA-512
symbols; `randombytes` is provided by `src/update/ed25519.cpp` using the OS
CSPRNG (`BCryptGenRandom` on Windows, `/dev/urandom` on Linux).
