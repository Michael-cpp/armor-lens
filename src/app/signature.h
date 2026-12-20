// SHA-512 and Ed25519 signature checking for release downloads.
#pragma once
#include <cstdint>
#include <string>

namespace app {

// SHA-512 of `data`, as 128 lowercase hex digits.
std::string sha512Hex(const std::string& data);

// True if `signature` (64 bytes) is a valid Ed25519 signature (RFC 8032) of `message` by the
// 32-byte public key `publicKey`.
bool ed25519Verify(const uint8_t publicKey[32], const std::string& message, const std::string& signature);

}  // namespace app
