#pragma once
// What the files that draw designs share. Not part of the library's
// interface: include display.h instead.

#include <string.h>

#include "display_render.h"

namespace display {
namespace detail {

// Blinking: half a second on, half a second off.
inline bool blinkOn(const FrameState& state) {
    return state.steady || (state.nowMs / 500) % 2 == 0;
}

inline bool isArriving(const DepartureView& d) { return !d.cancelled && d.minutes == 0; }

// Perceived brightness, 0..255: decides between black and white text on a
// line badge.
inline int luminance(uint32_t c) {
    const int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    return (r * 299 + g * 587 + b * 114) / 1000;
}

// "S+U Rathaus Spandau" without its "S+U ": the mark for the kind of station
// in front of a destination is the first thing to go when room is short.
inline const char* withoutStationMark(const char* text) {
    static const char* const kMarks[] = {"S+U ", "U+S ", "S ", "U "};
    for (const char* mark : kMarks) {
        const size_t len = strlen(mark);
        if (strncmp(text, mark, len) == 0 && text[len] != '\0') return text + len;
    }
    return text;
}

// The widest a line name gets in either font, normal-sized, before it is cut:
// nine glyphs of five columns and the gaps between them. The data sources
// hand over labels of up to nine characters and take care not to cut a
// train's number ("ICE 10056"), so that much is drawn whole.
constexpr int kMaxLineWidth = 9 * 5 + 8;

// Everything a design gets to draw one picture. `rows` has `count` entries,
// never more than the design shows, and none of their strings is null.
struct Scene {
    Frame& frame;
    const Settings& settings;
    const DepartureView* rows;
    int count;
    const FrameState& state;
};

// The designs modelled on the displays of other networks, see
// display_designs.cpp. Each draws the whole picture except the mark for old
// data, and keeps the two by two LEDs in the bottom right corner free for it.
void drawVrr(const Scene& scene);
void drawBogestra(const Scene& scene);
void drawSchwebebahn(const Scene& scene);
void drawKvb(const Scene& scene);
void drawMvg(const Scene& scene);
void drawHochbahn(const Scene& scene);
void drawVgf(const Scene& scene);
void drawDb(const Scene& scene);
void drawSbahnBerlin(const Scene& scene);
void drawLondon(const Scene& scene);

}  // namespace detail
}  // namespace display
