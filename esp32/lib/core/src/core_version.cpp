#include "core_version.h"

#include <ctype.h>
#include <string.h>

namespace core {

struct Parsed {
    long part[3];
    bool prerelease;
    bool valid;
};

static Parsed parse(const char* text) {
    Parsed out = {{0, 0, 0}, false, false};
    if (!text) return out;
    const char* p = text;
    if (*p == 'v' || *p == 'V') p++;
    if (!isdigit((unsigned char)*p)) return out;

    for (int i = 0; i < 3; i++) {
        if (!isdigit((unsigned char)*p)) return out;  // "1." or "1..2"
        long value = 0;
        int digits = 0;
        while (isdigit((unsigned char)*p)) {
            if (++digits > 6) return out;  // not a version, and would overflow
            value = value * 10 + (*p - '0');
            p++;
        }
        out.part[i] = value;
        if (*p != '.') break;
        if (i == 2) return out;  // a fourth component
        p++;
    }

    if (*p == '-' || *p == '+') {
        out.prerelease = (*p == '-');
        if (p[1] == '\0') return out;
    } else if (*p != '\0') {
        return out;
    }
    out.valid = true;
    return out;
}

bool isValidVersion(const char* text) { return parse(text).valid; }

int compareVersions(const char* a, const char* b) {
    const Parsed pa = parse(a), pb = parse(b);
    for (int i = 0; i < 3; i++) {
        if (pa.part[i] != pb.part[i]) return pa.part[i] < pb.part[i] ? -1 : 1;
    }
    if (pa.prerelease != pb.prerelease) return pa.prerelease ? -1 : 1;
    return 0;
}

bool isNewerVersion(const char* candidate, const char* current) {
    if (!parse(candidate).valid || !parse(current).valid) return false;
    return compareVersions(candidate, current) > 0;
}

}  // namespace core
