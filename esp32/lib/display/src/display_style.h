#pragma once
// Which design the matrix shows, and how that choice is named in the saved
// settings and in the web API.

#include "display_frame.h"

namespace display {

// The selectable designs. They are stored and exchanged by their id string
// (styleId()), never by number, so adding or reordering designs cannot change
// what an already configured device shows after a firmware update.
enum class Style : uint8_t {
    LedMatrix = 0,  // colourful: line badge in the line's colour, three rows
    BvgPlatform,    // BVG platform display: one colour, two rows, big line and minutes
    BvgCompact,     // the platform look in three rows of normal-sized text
};
constexpr int kStyleCount = 3;

// Colour of the one-colour designs.
enum class Theme : uint8_t {
    Bvg = 0,   // BVG original: signal yellow
    BvgWhite,  // white
    Amber,     // classic amber LEDs
    Red,       // the red of early LED signs
    Green,     // the green of early LED signs
    Custom,    // Settings::customColor
};
constexpr int kThemeCount = 6;

constexpr uint32_t kDefaultCustomColor = 0xF0D722;

struct Settings {
    Style style = Style::LedMatrix;
    Theme theme = Theme::Bvg;
    uint32_t customColor = kDefaultCustomColor;  // 0xRRGGBB
    // The row of a vehicle that is leaving now blinks once per second.
    bool blinkArriving = false;
};

// "led_matrix", "bvg_platform", "bvg_compact". The first two are the names
// the Home Assistant card uses for its styles; the third exists only here.
const char* styleId(Style style);
// False (and *out untouched) for anything that is not a known id.
bool styleFromId(const char* id, Style* out);

// "bvg", "bvg_white", "amber" (as in the Home Assistant card), "red",
// "green", "custom" (only here).
const char* themeId(Theme theme);
bool themeFromId(const char* id, Theme* out);

// "#rrggbb" (upper or lower case) to 0xRRGGBB. Anything else is rejected.
bool parseHexColor(const char* text, uint32_t* out);
// Writes "#rrggbb" and a terminating NUL: `out` needs 8 bytes.
void formatHexColor(uint32_t color, char* out);
// A colour so dark that the text could not be read is not accepted as the
// custom colour: the display would look switched off.
bool isUsableLedColor(uint32_t color);

// The LED colour of the one-colour designs as 0xRRGGBB.
uint32_t ledColor24(const Settings& settings);

// True for the designs that use a single colour (and therefore a theme).
bool isMonochrome(Style style);

// How many departures the design shows at once, never more than kMaxRows.
constexpr int kMaxRows = 3;
int rowsFor(Style style);

}  // namespace display
