#include "core_time.h"

#include <ctype.h>

namespace core {

int64_t daysFromCivil(int year, int month, int day) {
    // Howard Hinnant's algorithm; valid for the whole Gregorian calendar.
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (153u * (unsigned)(month + (month > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)day - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

// Reads exactly `digits` decimal digits; advances `p` only on success.
static bool readFixed(const char*& p, int digits, int* out) {
    int value = 0;
    for (int i = 0; i < digits; i++) {
        if (!isdigit((unsigned char)p[i])) return false;
        value = value * 10 + (p[i] - '0');
    }
    p += digits;
    *out = value;
    return true;
}

static bool expect(const char*& p, char c) {
    if (*p != c) return false;
    p++;
    return true;
}

bool parseIso8601(const char* text, int64_t* epochOut) {
    if (!text || !epochOut) return false;
    const char* p = text;

    int year, month, day, hour, minute, second;
    if (!readFixed(p, 4, &year) || !expect(p, '-') ||
        !readFixed(p, 2, &month) || !expect(p, '-') ||
        !readFixed(p, 2, &day)) return false;
    if (*p != 'T' && *p != 't' && *p != ' ') return false;
    p++;
    if (!readFixed(p, 2, &hour) || !expect(p, ':') ||
        !readFixed(p, 2, &minute) || !expect(p, ':') ||
        !readFixed(p, 2, &second)) return false;

    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        hour > 23 || minute > 59 || second > 60) return false;

    // Fractional seconds carry nothing a departure board needs.
    if (*p == '.' || *p == ',') {
        p++;
        if (!isdigit((unsigned char)*p)) return false;
        while (isdigit((unsigned char)*p)) p++;
    }

    int64_t offsetSeconds = 0;
    if (*p == 'Z' || *p == 'z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        const int sign = (*p == '-') ? -1 : 1;
        p++;
        int offHour, offMinute = 0;
        if (!readFixed(p, 2, &offHour)) return false;
        if (*p == ':') p++;
        if (isdigit((unsigned char)*p) && !readFixed(p, 2, &offMinute)) return false;
        if (offHour > 14 || offMinute > 59) return false;
        offsetSeconds = sign * (offHour * 3600 + offMinute * 60);
    }
    if (*p != '\0') return false;

    const int64_t local = daysFromCivil(year, month, day) * 86400
                        + hour * 3600 + minute * 60 + second;
    *epochOut = local - offsetSeconds;
    return true;
}

int minutesUntil(int64_t when, int64_t now) {
    if (when <= now) return 0;
    return (int)((when - now) / 60);
}

bool isPlausibleEpoch(int64_t epoch) {
    return epoch > 1700000000;  // 2023-11-14 — earlier than any build of this firmware
}

}  // namespace core
