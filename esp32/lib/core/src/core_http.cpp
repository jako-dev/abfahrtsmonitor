#include "core_http.h"

#include <ctype.h>
#include <string.h>

namespace core {

// Host and port of an authority; `port` is 0 when none is given.
static bool splitAuthority(const char* authority, size_t length, char* host, size_t hostSize, long* port) {
    *port = 0;
    if (!authority || length == 0) return false;

    size_t hostLength = length;
    if (authority[0] == '[') {                       // IPv6 literal
        const char* close = (const char*)memchr(authority, ']', length);
        if (!close) return false;
        hostLength = (size_t)(close - authority) + 1;
        if (hostLength < length) {
            if (authority[hostLength] != ':') return false;
        }
    } else {
        const char* colon = (const char*)memchr(authority, ':', length);
        if (colon) hostLength = (size_t)(colon - authority);
    }

    if (hostLength < length) {                       // ":port"
        const char* p = authority + hostLength + 1;
        const char* end = authority + length;
        if (p == end) return false;
        long value = 0;
        for (; p < end; p++) {
            if (!isdigit((unsigned char)*p)) return false;
            value = value * 10 + (*p - '0');
            if (value > 65535) return false;
        }
        *port = value;
    }

    while (hostLength > 0 && authority[hostLength - 1] == '.') hostLength--;   // "name.local."
    if (hostLength == 0 || hostLength >= hostSize) return false;
    for (size_t i = 0; i < hostLength; i++) {
        const unsigned char c = (unsigned char)authority[i];
        if (c <= ' ' || c == '/' || c == '@' || c == '\\' || c == '?' || c == '#') return false;
        host[i] = (char)tolower(c);
    }
    host[hostLength] = '\0';
    return true;
}

bool normalizeHost(const char* authority, char* out, size_t outSize) {
    long port;
    return authority && splitAuthority(authority, strlen(authority), out, outSize, &port);
}

bool isAllowedHost(const char* hostHeader, const char* const* allowed, int allowedCount) {
    char host[96];
    if (!normalizeHost(hostHeader, host, sizeof(host))) return false;
    for (int i = 0; i < allowedCount; i++) {
        char candidate[96];
        if (!allowed[i] || !allowed[i][0]) continue;
        if (!normalizeHost(allowed[i], candidate, sizeof(candidate))) continue;
        if (strcmp(host, candidate) == 0) return true;
    }
    return false;
}

bool isSameOrigin(const char* originOrReferer, const char* hostHeader) {
    if (!originOrReferer || !hostHeader) return false;
    static const char scheme[] = "http://";
    const size_t schemeLength = sizeof(scheme) - 1;
    for (size_t i = 0; i < schemeLength; i++) {
        if (tolower((unsigned char)originOrReferer[i]) != scheme[i]) return false;
    }
    const char* authority = originOrReferer + schemeLength;
    const size_t authorityLength = strcspn(authority, "/?#");

    char a[96], b[96];
    long portA, portB;
    if (!splitAuthority(authority, authorityLength, a, sizeof(a), &portA)) return false;
    if (!splitAuthority(hostHeader, strlen(hostHeader), b, sizeof(b), &portB)) return false;
    if (portA == 0) portA = 80;
    if (portB == 0) portB = 80;
    return portA == portB && strcmp(a, b) == 0;
}

bool isTrustedOrigin(const char* origin, const char* referer, const char* hostHeader) {
    if (origin && origin[0]) return isSameOrigin(origin, hostHeader);
    if (referer && referer[0]) return isSameOrigin(referer, hostHeader);
    return true;
}

}  // namespace core
