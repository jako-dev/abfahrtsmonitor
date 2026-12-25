#pragma once
// Small checks on the fields of the firmware update manifest — pure, unit
// tested on the host. The manifest itself is parsed with ArduinoJson in the
// firmware; these functions decide whether its values may be used.

#include <stddef.h>
#include <stdint.h>

namespace core {

// A release tag that is safe to put into a download URL: 1 to 32 characters
// out of letters, digits, '.', '_' and '-', and no "..".
bool isSafeReleaseTag(const char* tag);

// Exactly `byteCount * 2` hexadecimal digits.
bool isHexDigest(const char* hex, size_t byteCount);

// Does the digest equal the hexadecimal text (upper or lower case)?
// False for malformed text.
bool digestEqualsHex(const uint8_t* digest, size_t byteCount, const char* hex);

}  // namespace core
