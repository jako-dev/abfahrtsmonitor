#pragma once
// When the display is lit, dimmed or dark — pure, unit tested on the host.

#include <stddef.h>
#include <stdint.h>

namespace core {

// One night: from `start` o'clock of its day until `end` o'clock, on the
// following day if `end` is not later than `start` ("22 to 6"). Equal hours,
// or `on` false: no night on that day.
struct Night {
    bool on = true;
    uint8_t start = 22;  // 0..23
    uint8_t end = 6;     // 0..23
};

// One night per weekday, by the day it begins on: index 0 is Sunday, as in
// struct tm's tm_wday.
struct NightPlan {
    Night days[7];

    // Is it night at this hour? The night that began the day before counts
    // until it ends.
    bool isNight(int weekday, int hour) const;
    // Are all seven nights the same?
    bool isUniform() const;
};

// "22-6,22-6,22-6,22-6,22-6,-,0-9": the seven nights, Sunday first, "-" for
// none. This is how the plan is stored and exchanged with the page.
constexpr size_t kNightPlanTextBytes = 7 * 6;  // "23-10," each, the last with a NUL
void formatNightPlan(const NightPlan& plan, char* out);  // kNightPlanTextBytes
// False (and *out untouched) for anything else.
bool parseNightPlan(const char* text, NightPlan* out);

enum class Light : uint8_t {
    Normal,    // the brightness that is set
    Dimmed,    // night, and the owner wants it dim rather than dark
    NightOff,  // night, dark
    Off        // switched off by hand
};

// What the on/off switch (device button, page, Home Assistant) and the night
// plan together make of the display.
//
// Off stays off until somebody switches on. On during a dark or dim night
// means "I want to read it now": normal brightness until that night is over.
class PowerSwitch {
public:
    // Call regularly. `night`: is it night by the plan (false while the time
    // is not known or the night mode is off)? `dim`: nights are dim, not dark.
    void update(bool night, bool dim);
    void set(bool on);
    // The button: lights a dark display, darkens a lit one.
    void toggle();
    Light light() const;
    bool isDark() const { return light() == Light::Off || light() == Light::NightOff; }

private:
    bool off_ = false;
    bool awake_ = false;  // switched on during this night
    bool night_ = false;
    bool dim_ = false;
};

}  // namespace core
