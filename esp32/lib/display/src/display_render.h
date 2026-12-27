#pragma once
// The designs: turn a list of departures into a picture.

#include "display_frame.h"
#include "display_qr.h"
#include "display_style.h"
#include "display_text.h"

namespace display {

// One departure as the designs need it. The strings are borrowed for the
// duration of the call, nothing is kept. A null string is drawn as an empty
// one.
struct DepartureView {
    const char* line;       // "U7", "M41", "RE1"
    const char* direction;  // destination, UTF-8
    const char* product;    // "subway", "suburban", "tram", "bus", "ferry", "express", "regional"
    int minutes;            // whole minutes until departure; negative = unknown
    int delaySeconds;
    bool cancelled;
    // The local clock time at which it is now expected to leave, for the
    // design that shows clock times. hasTime false: not known, the design
    // falls back to the minutes.
    bool hasTime = false;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    // Its place among all departures of the stop, counted from 1, for the
    // design that numbers them: while the panel scrolls, the top row is not
    // the first. 0: not known, the design counts the rows it draws.
    uint8_t position = 0;
};

// The local date and time, for the designs with a clock.
struct WallClock {
    bool valid = false;  // false until the device knows the time
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t weekday = 0;  // 0 = Sunday ... 6 = Saturday
    uint8_t day = 1;
    uint8_t month = 1;
    uint16_t year = 2000;
};

struct FrameState {
    uint32_t nowMs = 0;   // millis(); drives everything that blinks
    bool stale = false;   // the data is old: show the warning mark
    // Draw everything that blinks in its lit state. For a picture that stays
    // on the panel for a while without being redrawn, such as during a
    // network request: nothing may be caught in its dark half-second then.
    bool steady = false;
    // Every departure of the stop, not only the rows drawn, is of the same
    // line. The designs whose original names no line (it serves one line
    // only) leave the line out then and have the room for the destination.
    bool singleLine = false;
    WallClock clock{};
};

// Clears the frame and draws the first rowsFor(settings.style) entries of
// `rows` in the chosen design. `count` may be smaller (the rest stays dark)
// or larger (the surplus is ignored).
void renderDepartures(Frame& frame, const Settings& settings, const DepartureView* rows, int count,
                      const FrameState& state);

// Clears the frame and draws up to three short lines, centred horizontally
// and as a block vertically. A line that is too long for the display is cut
// and ends in ".". For status texts such as "Warte auf Daten...".
void drawMessage(Frame& frame, const char* const* lines, int count, Color color);

// The same beside a QR code (display_qr.h): the code fills the full height at
// the left edge, the lines share the 94 LEDs next to it (18 characters each).
// An empty code leaves the whole width to the lines.
void drawQrMessage(Frame& frame, const QrCode& code, const char* const* lines, int count, Color color);

// Pictures to check a freshly wired panel with. Step 0 names the two panels
// as seen from the front and marks the upper edge; the others light every LED
// in one colour and say which one it should be, or every second LED.
constexpr int kTestPatternSteps = 6;
void drawTestPattern(Frame& frame, int step);

// The colour for status texts that goes with the chosen design: the colour
// of its text (textColor24()).
Color messageColor(const Settings& settings);

// The colour of a line as 0xRRGGBB: Berlin's S- and U-Bahn lines have their
// own, everything else gets the colour of its product.
uint32_t lineColor24(const char* product, const char* line);

// The same for the design modelled on München's U-Bahn: the colours of
// München's U-Bahn lines U1 to U8, and the colour of its product for
// everything else. Berlin's line colours stay out of it: München has an S1
// and an S8 of its own.
uint32_t lineColorMvg24(const char* product, const char* line);

}  // namespace display
