#include "core_manifest.h"

#include <string.h>

namespace core {

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool isSafeReleaseTag(const char* tag) {
    if (!tag) return false;
    size_t len = strlen(tag);
    if (len == 0 || len > 32) return false;
    for (size_t i = 0; i < len; i++) {
        char c = tag[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) return false;
        if (c == '.' && tag[i + 1] == '.') return false;
    }
    return true;
}

bool isHexDigest(const char* hex, size_t byteCount) {
    if (!hex || strlen(hex) != byteCount * 2) return false;
    for (size_t i = 0; i < byteCount * 2; i++) {
        if (hexValue(hex[i]) < 0) return false;
    }
    return true;
}

bool digestEqualsHex(const uint8_t* digest, size_t byteCount, const char* hex) {
    if (!digest || !isHexDigest(hex, byteCount)) return false;
    // No early exit: the comparison takes the same time wherever it differs.
    uint8_t diff = 0;
    for (size_t i = 0; i < byteCount; i++) {
        uint8_t value = (uint8_t)((hexValue(hex[2 * i]) << 4) | hexValue(hex[2 * i + 1]));
        diff |= (uint8_t)(value ^ digest[i]);
    }
    return diff == 0;
}

}  // namespace core
