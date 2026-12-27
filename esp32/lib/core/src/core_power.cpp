#include "core_power.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace core {

bool NightPlan::isNight(int weekday, int hour) const {
    if (weekday < 0 || weekday > 6 || hour < 0 || hour > 23) return false;
    const Night& today = days[weekday];
    if (today.on && today.start != today.end) {
        if (today.start < today.end) {
            if (hour >= today.start && hour < today.end) return true;
        } else if (hour >= today.start) {
            return true;
        }
    }
    const Night& before = days[(weekday + 6) % 7];
    return before.on && before.start > before.end && hour < before.end;
}

bool NightPlan::isUniform() const {
    for (int i = 1; i < 7; i++) {
        if (days[i].on != days[0].on) return false;
        if (days[0].on && (days[i].start != days[0].start || days[i].end != days[0].end)) return false;
    }
    return true;
}

void formatNightPlan(const NightPlan& plan, char* out) {
    char* p = out;
    for (int i = 0; i < 7; i++) {
        if (i > 0) *p++ = ',';
        const Night& night = plan.days[i];
        if (night.on) p += snprintf(p, 6, "%u-%u", night.start % 24u, night.end % 24u);
        else *p++ = '-';
    }
    *p = '\0';
}

static bool readHour(const char*& p, uint8_t* out) {
    if (!isdigit((unsigned char)*p)) return false;
    int value = *p++ - '0';
    if (isdigit((unsigned char)*p)) value = value * 10 + (*p++ - '0');
    if (value > 23) return false;
    *out = (uint8_t)value;
    return true;
}

bool parseNightPlan(const char* text, NightPlan* out) {
    if (!text || !out) return false;
    NightPlan plan;
    const char* p = text;
    for (int i = 0; i < 7; i++) {
        if (i > 0 && *p++ != ',') return false;
        Night& night = plan.days[i];
        if (*p == '-') {
            p++;
            night.on = false;
            continue;
        }
        if (!readHour(p, &night.start) || *p != '-') return false;
        p++;
        if (!readHour(p, &night.end)) return false;
    }
    if (*p != '\0') return false;
    *out = plan;
    return true;
}

void PowerSwitch::update(bool night, bool dim) {
    if (!night) awake_ = false;
    night_ = night;
    dim_ = dim;
}

void PowerSwitch::set(bool on) {
    off_ = !on;
    awake_ = on && night_;
}

void PowerSwitch::toggle() { set(isDark()); }

Light PowerSwitch::light() const {
    if (off_) return Light::Off;
    if (!night_ || awake_) return Light::Normal;
    return dim_ ? Light::Dimmed : Light::NightOff;
}

}  // namespace core
