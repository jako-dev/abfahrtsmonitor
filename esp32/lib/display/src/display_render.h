#pragma once
// The designs: turn a list of departures into a picture.

#include "display_frame.h"
#include "display_style.h"
#include "display_text.h"

namespace display {

// One departure as the designs need it. The strings are borrowed for the
// duration of the call, nothing is kept.
struct DepartureView {
    const char* line;       // "U7", "M41", "RE1"
    const char* direction;  // destination, UTF-8
    const char* product;    // "subway", "suburban", "tram", "bus", "ferry", "express", "regional"
    int minutes;            // whole minutes until departure; negative = unknown
    int delaySeconds;
    bool cancelled;
};

struct FrameState {
    uint32_t nowMs;  // millis(); drives everything that blinks
    bool stale;      // the data is old: show the warning mark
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

// The colour for status texts that goes with the chosen design: the LED
// colour for the one-colour designs, yellow for the colourful one.
Color messageColor(const Settings& settings);

// The colour of a line as 0xRRGGBB: Berlin's S- and U-Bahn lines have their
// own, everything else gets the colour of its product.
uint32_t lineColor24(const char* product, const char* line);

}  // namespace display
