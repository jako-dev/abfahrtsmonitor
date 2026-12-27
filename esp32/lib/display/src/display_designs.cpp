// The designs modelled on the departure displays of other networks.
//
// Each follows photographs of the original: what stands where, how the
// minutes are written, which colours it has. How a vehicle that is leaving
// is written is taken from the original where a photograph shows it; for
// bogestra, schwebebahn, mvg and vgf none does, and they follow their
// neighbours ("sofort") or their own column of bare numbers ("0"). What a
// 128 x 32 matrix cannot show (a second typeface, a printed frame, a clock
// beside the panel) is left out, and so is what the departure data does not
// hold: the stops on the way, the length of a train, the platform.
//
// Every design keeps the two by two LEDs in the bottom right corner free,
// with a dark LED around them: that is where renderDepartures() puts the
// mark for old data.

#include <stdio.h>
#include <string.h>

#include "display_internal.h"

namespace display {
namespace detail {

namespace {

const char kCancelled[] = "f\xC3\xA4llt aus";
const char kUnknown[] = "--";

inline int maxOf(int a, int b) { return a > b ? a : b; }
inline int minOf(int a, int b) { return a < b ? a : b; }

// The widest name of a line that has three characters, in the narrow font:
// "M41" takes an LED more than "142".
inline int widestOfThree() { return textWidth("M00", kNarrow); }

// The row of a vehicle that is leaving is dark for every other half second,
// when the setting asks for it.
inline bool hidden(const Scene& scene, const DepartureView& d) {
    return scene.settings.blinkArriving && isArriving(d) && !blinkOn(scene.state);
}

// Draws `text` so that it ends just left of `right`. Returns the x where it
// starts.
int drawRight(Frame& frame, const char* text, int right, int y, Color color,
              TextStyle style = kWide) {
    const int x = right - textWidth(text, style);
    drawText(frame, text, x, y, color, style);
    return x;
}

// The name of a line, cut if a data source hands over an overlong one.
// Returns the width drawn.
int drawLine(Frame& frame, const char* line, int x, int y, Color color, TextStyle style = kWide) {
    return drawTextFitted(frame, line, kMaxLineWidth, x, y, color, style);
}

// A destination between `x` and `right`: first without the mark for the kind
// of station, then cut.
void drawDestination(Frame& frame, const char* dest, int x, int right, int y, Color color,
                     TextStyle style = kWide) {
    const int maxWidth = right - x;
    if (maxWidth <= 0) return;
    if (textWidth(dest, style) > maxWidth) dest = withoutStationMark(dest);
    drawTextFitted(frame, dest, maxWidth, x, y, color, style);
}

void formatNumber(char* out, size_t size, int value) { snprintf(out, size, "%d", value); }

// The colour of the text on a badge in a line's colour, for the designs
// whose original writes every line in white: white, and black only on a
// colour as light as the yellow of Berlin's U4, where white cannot be read.
inline Color badgeText(uint32_t lineColor, Color white) {
    return luminance(lineColor) > 160 ? kBlack : white;
}

// Copies `text` for a design written in capitals: "ß" becomes "ss" and is
// then drawn as "SS" ("GROSSHANSDORF"). The font has no capital for it, and
// the small one reads as a B among bold capitals. Both take two bytes, so
// the text keeps its length; one too long for `out` is cut between two
// characters.
void copyForCaps(char* out, size_t size, const char* text) {
    size_t n = 0;
    while (text[n] && n + 1 < size) {
        out[n] = text[n];
        n++;
    }
    if (text[n]) {
        // Cut: drop the bytes of a character that did not get in whole.
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) n--;
    }
    out[n] = '\0';
    for (size_t i = 0; i + 1 < n; i++) {
        if ((unsigned char)out[i] == 0xC3 && (unsigned char)out[i + 1] == 0x9F) {
            out[i] = 's';
            out[i + 1] = 's';
        }
    }
}

// The time column of a row in a list, ending left of `right`: "fällt aus",
// "--", the word for a vehicle that is leaving, or the minutes with their
// unit. The number stands `gap` LEDs in front of the unit, so that the units
// of all rows form a column. `now` null writes a leaving vehicle as 0
// minutes, an empty `now` leaves its time blank; an empty `unit` gives the
// bare number. Returns the x where the text starts.
int drawMinutes(Frame& frame, const DepartureView& d, int right, int y, Color color,
                const char* now, const char* unit, int gap, TextStyle style = kWide) {
    if (d.cancelled) return drawRight(frame, kCancelled, right, y, color, style);
    if (d.minutes < 0) return drawRight(frame, kUnknown, right, y, color, style);
    if (d.minutes == 0 && now) return drawRight(frame, now, right, y, color, style);
    char number[12];
    formatNumber(number, sizeof(number), d.minutes);
    int x = right;
    if (unit[0]) x = drawRight(frame, unit, right, y, color, style) - gap;
    return drawRight(frame, number, x, y, color, style);
}

// "11:31", or "--:--" while the device does not know the time.
void formatClock(char* out, size_t size, const WallClock& clock) {
    if (!clock.valid) {
        snprintf(out, size, "--:--");
        return;
    }
    snprintf(out, size, "%02d:%02d", clock.hour % 24, clock.minute % 60);
}

// Where the destinations of a list start: one blank right of the widest
// line on the panel, so that they form a column without giving away room
// that no line needs. The column is made for lines of two or three
// characters: shorter ones do not pull it left (it would move with every
// one-digit line), and a longer one ("ICE 578") pushes only its own
// destination to the right, see destinationX().
int destinationColumn(const Scene& scene, TextStyle style = kWide) {
    const int shortest = textWidth("00", style), longest = textWidth("000", style);
    int widest = shortest;
    for (int i = 0; i < scene.count; i++) {
        widest = maxOf(widest, minOf(textWidth(scene.rows[i].line, style), longest));
    }
    return widest + 4;
}

// Where the destination of one row starts: in the column, or one blank
// right of a line that reaches into it.
int destinationX(const DepartureView& d, int column, TextStyle style = kWide) {
    return maxOf(column, minOf(textWidth(d.line, style), kMaxLineWidth) + 4);
}
// Where the times of a list end that fills the panel down to the last row.
// The LEDs right of it stay dark, for the mark for old data.
const int kListRight = kWidth - 3;

// ===== vrr: Rhine-Ruhr =====
//
// The amber displays of Rheinbahn, Ruhrbahn and DSW21: four rows, the line
// as plain text, "sofort" and "6 Min" with the units in one column.

}  // namespace

void drawVrr(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color amber = rgb24(textColor24(scene.settings));
    // The originals leave a wide gap after the line.
    const int destX = destinationColumn(scene) + 2;
    for (int i = 0; i < scene.count; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int y = i * 8;
        drawLine(frame, d.line, 0, y, amber);
        const int timeX = drawMinutes(frame, d, kListRight, y, amber, "sofort", "Min", 2);
        drawDestination(frame, d.direction, destinationX(d, destX), timeX - 3, y, amber);
    }
}

// ===== bogestra: Bochum, Gelsenkirchen =====
//
// Weekday, date and clock above a thin line, then three departures with
// "in  3 Min": "in" and "Min" each in a column of their own.

namespace {

const uint32_t kBogestraRule = 0x7A5400;
// Dark LEDs between the date and the widest clock time.
const int kBogestraDateGap = 4;

}  // namespace

void drawBogestra(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color amber = rgb24(textColor24(scene.settings));
    const WallClock& clock = scene.state.clock;

    char time[8];
    formatClock(time, sizeof(time), clock);
    drawRight(frame, time, kWidth, 0, amber);
    if (clock.valid) {
        static const char* const kWeekdays[7] = {"Sonntag",    "Montag",  "Dienstag", "Mittwoch",
                                                 "Donnerstag", "Freitag", "Samstag"};
        static const char* const kShortWeekdays[7] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
        const int weekday = clock.weekday % 7;
        const int day = clock.day % 100, month = clock.month % 100, year = clock.year % 10000;
        // The longest way of writing the date that leaves a gap before the
        // clock: "Donnerstag, 31.12.2026" does not, "Sonntag, 13.01.2019"
        // does. Measured against the widest clock time, not the current
        // one ("11:11" is narrower than "00:00"): the date must not change
        // its form while the day runs.
        const int room = kWidth - textWidth("00:00", kWide) - kBogestraDateGap;
        char date[32];
        snprintf(date, sizeof(date), "%s, %02d.%02d.%04d", kWeekdays[weekday], day, month, year);
        if (textWidth(date, kWide) > room) {
            snprintf(date, sizeof(date), "%s, %02d.%02d.%02d", kWeekdays[weekday], day, month,
                     year % 100);
        }
        if (textWidth(date, kWide) > room) {
            snprintf(date, sizeof(date), "%s, %02d.%02d.%02d", kShortWeekdays[weekday], day, month,
                     year % 100);
        }
        drawTextFitted(frame, date, room, 0, 0, amber, kWide);
    }
    // Four lines of text and the rule fill the panel to the last LED, so the
    // rule has to touch the date. It is dimmer than the text to stay apart
    // from it.
    frame.fillRect(0, 7, kWidth, 1, rgb24(kBogestraRule));

    const int unitWidth = textWidth("Min", kWide);
    const int twoDigits = textWidth("00", kWide);
    const int destX = destinationColumn(scene);
    for (int i = 0; i < scene.count; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int y = 9 + i * 8;
        drawLine(frame, d.line, 0, y, amber);
        int timeX;
        if (d.cancelled || d.minutes <= 0) {
            timeX = drawMinutes(frame, d, kListRight, y, amber, "sofort", "Min", 2);
        } else {
            char number[12];
            formatNumber(number, sizeof(number), d.minutes);
            const int numberRight = kListRight - unitWidth - 2;
            drawRight(frame, "Min", kListRight, y, amber);
            drawRight(frame, number, numberRight, y, amber);
            // Up to 99 minutes the "in" stays where it is.
            const int field = maxOf(textWidth(number, kWide), twoDigits);
            timeX = drawRight(frame, "in", numberRight - field - 3, y, amber);
        }
        drawDestination(frame, d.direction, destinationX(d, destX), timeX - 3, y, amber);
    }
}

// ===== schwebebahn: Wuppertal suspension railway, displays of 2026 =====
//
// Two departures with "3 min" in lower case, a thin line down the whole
// panel and beside it a big clock whose colon blinks. The original names no
// line, there is only the one: at a stop of a single line the line is left
// out here too, and "Oberbarmen" fits beside "sofort".

namespace {

// The clock's digits, five LEDs wide and ten high, two LEDs to a stroke. One
// byte per row, bit 4 is the left column. Six LEDs each would look more like
// the original, but then "Oberbarmen" and "sofort" do not fit on one line.
const int kClockDigitWidth = 5;
const int kClockDigitHeight = 10;
const uint8_t kClockDigits[10][kClockDigitHeight] = {
    {0x0E, 0x1F, 0x1B, 0x1B, 0x1B, 0x1B, 0x1B, 0x1B, 0x1F, 0x0E},  // 0
    {0x03, 0x07, 0x0F, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03},  // 1
    {0x0E, 0x1F, 0x1B, 0x03, 0x07, 0x0E, 0x1C, 0x18, 0x1F, 0x1F},  // 2
    {0x0E, 0x1F, 0x1B, 0x03, 0x0E, 0x0E, 0x03, 0x1B, 0x1F, 0x0E},  // 3
    {0x03, 0x07, 0x0F, 0x1B, 0x1B, 0x1F, 0x1F, 0x03, 0x03, 0x03},  // 4
    {0x1F, 0x1F, 0x18, 0x1E, 0x1F, 0x03, 0x03, 0x1B, 0x1F, 0x0E},  // 5
    {0x0E, 0x1F, 0x18, 0x1E, 0x1F, 0x1B, 0x1B, 0x1B, 0x1F, 0x0E},  // 6
    {0x1F, 0x1F, 0x03, 0x06, 0x06, 0x0C, 0x0C, 0x18, 0x18, 0x18},  // 7
    {0x0E, 0x1F, 0x1B, 0x1B, 0x0E, 0x0E, 0x1B, 0x1B, 0x1F, 0x0E},  // 8
    {0x0E, 0x1F, 0x1B, 0x1B, 0x1F, 0x0F, 0x03, 0x03, 0x1F, 0x0E},  // 9
};

void drawClockDigit(Frame& frame, int digit, int x, int y, Color color) {
    if (digit < 0 || digit > 9) return;
    for (int r = 0; r < kClockDigitHeight; r++) {
        for (int c = 0; c < kClockDigitWidth; c++) {
            if ((kClockDigits[digit][r] >> (kClockDigitWidth - 1 - c)) & 1) {
                frame.set(x + c, y + r, color);
            }
        }
    }
}

// The line between departures and clock, and the clock: two digits, the
// colon with a dark LED either side, two digits, up to the panel's edge.
const int kSchwebebahnRuleX = 99;
const int kSchwebebahnClockX = 102;
const int kSchwebebahnClockY = 11;
const int kSchwebebahnDigitX[4] = {0, 6, 15, 21};
const int kSchwebebahnColonX = 12;
const int kSchwebebahnRowY[2] = {7, 18};

}  // namespace

void drawSchwebebahn(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color orange = rgb24(textColor24(scene.settings));

    frame.fillRect(kSchwebebahnRuleX, 0, 1, kHeight, orange);
    const WallClock& clock = scene.state.clock;
    int x = kSchwebebahnClockX;
    const int y = kSchwebebahnClockY;
    if (clock.valid) {
        const int digits[4] = {(clock.hour % 24) / 10, (clock.hour % 24) % 10,
                               (clock.minute % 60) / 10, (clock.minute % 60) % 10};
        for (int i = 0; i < 4; i++) {
            drawClockDigit(frame, digits[i], x + kSchwebebahnDigitX[i], y, orange);
        }
    } else {
        // Not known yet: a dash for each digit.
        for (int i = 0; i < 4; i++) {
            frame.fillRect(x + kSchwebebahnDigitX[i], y + 4, kClockDigitWidth, 2, orange);
        }
    }
    if (blinkOn(scene.state)) {
        frame.fillRect(x + kSchwebebahnColonX, y + 2, 2, 2, orange);
        frame.fillRect(x + kSchwebebahnColonX, y + 6, 2, 2, orange);
    }

    // The minutes end two LEDs before the line.
    const int right = kSchwebebahnRuleX - 2;
    const bool showLine = !scene.state.singleLine;
    const int destX = destinationColumn(scene);
    for (int i = 0; i < scene.count && i < 2; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int rowY = kSchwebebahnRowY[i];
        const int timeX = drawMinutes(frame, d, right, rowY, orange, "sofort", "min", 3);
        // "fällt aus" is wide and the rows are short: a line of nine
        // characters is cut before it runs into the words.
        if (showLine) {
            drawTextFitted(frame, d.line, minOf(kMaxLineWidth, timeX - 3), 0, rowY, orange, kWide);
        }
        drawDestination(frame, d.direction, showLine ? destinationX(d, destX) : 0, timeX - 3, rowY,
                        orange);
    }
}

// ===== kvb: Köln, the screens of 2021 =====
//
// White on rows that are dark blue and black in turn, the line in a light
// box. The row of a vehicle that is leaving is turned round: dark on light,
// with "Sofort". The stripes stay where they are, as on the photograph: a
// black row follows the light one, then a blue one.

namespace {

const int kKvbRowHeight = 10;
const int kKvbBoxHeight = 9;
const int kKvbBoxWidth = 19;  // three characters of the narrow font, also "M41"
const int kKvbMaxLineWidth = kMaxLineWidth;
const uint32_t kKvbStripe = 0x0C1A50;
const uint32_t kKvbBox = 0xDCE4F5;
// The light row. Dimmer than the boxes: it lights a third of the panel.
const uint32_t kKvbLight = 0x8A92AA;

}  // namespace

void drawKvb(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color white = rgb24(textColor24(scene.settings));
    const Color stripe = rgb24(kKvbStripe), box = rgb24(kKvbBox), light = rgb24(kKvbLight);

    for (int i = 0; i < 3; i++) {
        const int y = i * kKvbRowHeight;
        // The last row ends with its box: the LEDs below it belong to the
        // mark for old data.
        const int height = i == 2 ? kKvbBoxHeight : kKvbRowHeight;
        Color ground = kBlack;
        if (i % 2 == 0) {
            ground = stripe;
            frame.fillRect(0, y, kWidth, height, stripe);
        }
        if (i >= scene.count) continue;
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;

        const bool now = isArriving(d);
        Color text = white;
        if (now) {
            ground = light;
            text = kBlack;
            frame.fillRect(0, y, kWidth, height, light);
        }

        // The line, centred in its box. On the light row the box is only an
        // outline, a column wider either side so that it keeps clear of the
        // letters. The destination then starts an LED closer to it, so that
        // it stays in the column of the other rows.
        const int lineWidth = minOf(textWidth(d.line, kNarrow), kKvbMaxLineWidth);
        int boxWidth = maxOf(lineWidth + (now ? 6 : 4), kKvbBoxWidth);
        // The outline of an "M41" is as wide as that of a "142", so that it
        // does not push the destination out of the column.
        if (now && lineWidth <= widestOfThree()) boxWidth = minOf(boxWidth, kKvbBoxWidth + 1);
        frame.fillRect(0, y, boxWidth, kKvbBoxHeight, now ? kBlack : box);
        if (now) frame.fillRect(1, y + 1, boxWidth - 2, kKvbBoxHeight - 2, light);
        // Rounded: the four corners take the colour of the row.
        frame.set(0, y, ground);
        frame.set(boxWidth - 1, y, ground);
        frame.set(0, y + kKvbBoxHeight - 1, ground);
        frame.set(boxWidth - 1, y + kKvbBoxHeight - 1, ground);
        drawTextFitted(frame, d.line, kKvbMaxLineWidth, (boxWidth - lineWidth) / 2, y + 1, kBlack,
                       kNarrow);

        const int timeX = drawMinutes(frame, d, kWidth - 1, y + 1, text, "Sofort", "Min", 3);
        const int destX = boxWidth + (now && boxWidth > kKvbBoxWidth ? 2 : 3);
        drawDestination(frame, d.direction, destX, timeX - 3, y + 1, text);
    }
}

// ===== mvg: München U-Bahn =====
//
// White on blue. "Min." above a thin rule heads the column of the minutes,
// which are bare numbers; the line stands in a box of its colour.

namespace {

const int kMvgRight = kWidth - 2;
const int kMvgBadgeY[2] = {10, 21};
const int kMvgBadgeHeight = 9;
const int kMvgMaxLineWidth = kMaxLineWidth;

}  // namespace

void drawMvg(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color white = rgb24(textColor24(scene.settings));
    frame.fillRect(0, 0, kWidth, kHeight, rgb24(backgroundColor24(Style::Mvg)));

    drawRight(frame, "Min.", kMvgRight, 0, white);
    frame.fillRect(1, 8, kWidth - 2, 1, white);

    // The badges are equally wide, as on the original, so that the
    // destinations start in one column: as wide as the widest line on the
    // panel needs. Made for lines of two or three characters; a longer one
    // widens only its own badge.
    int common = textWidth("00", kNarrow);
    for (int i = 0; i < scene.count && i < 2; i++) {
        const int width = textWidth(scene.rows[i].line, kNarrow);
        common = maxOf(common, width <= widestOfThree() ? width : textWidth("000", kNarrow));
    }

    for (int i = 0; i < scene.count && i < 2; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int y = kMvgBadgeY[i];

        const uint32_t lineColor = lineColorMvg24(d.product, d.line);
        const int lineWidth = minOf(textWidth(d.line, kNarrow), kMvgMaxLineWidth);
        const int badgeWidth = maxOf(lineWidth, common) + 4;
        frame.fillRect(1, y, badgeWidth, kMvgBadgeHeight, rgb24(lineColor));
        drawTextFitted(frame, d.line, kMvgMaxLineWidth, 1 + (badgeWidth - lineWidth) / 2, y + 1,
                       badgeText(lineColor, white), kNarrow);

        const int timeX = drawMinutes(frame, d, kMvgRight, y + 1, white, nullptr, "", 0);
        drawDestination(frame, d.direction, 1 + badgeWidth + 3, timeX - 3, y + 1, white);
    }
}

// ===== hochbahn: Hamburg U-Bahn, the red and green displays of 1996 =====
//
// One train: its line cut out of a filled box that stands on the upper
// rule, the destination in bold capitals, and bottom right "fährt sofort" or
// "in 5 Minuten". Between the two green rules the original names the stops
// on the way. The departure data does not have them, so the train after this
// one stands there.

namespace {

const uint32_t kHochbahnBox = 0xFF3C14;
const uint32_t kHochbahnThin = 0xFF5A1E;
const uint32_t kHochbahnGreen = 0x78D214;
// The departure text ends here: a tenth of the panel short of the edge.
const int kHochbahnTimeRight = 116;
// Extra LEDs between the letters of a short destination, and how much of the
// room must stay empty for a destination to count as short.
const int kHochbahnSpacing = 3;
const int kHochbahnSpacedMargin = 24;

// Draws a text glyph by glyph with `extra` LEDs more between the glyphs.
void drawSpaced(Frame& frame, const char* text, int x, int y, Color color, TextStyle style,
                int extra) {
    const char* p = text;
    while (*p) {
        const char* start = p;
        nextGlyph(p);
        char glyph[8];
        const size_t len = minOf((int)(p - start), (int)sizeof(glyph) - 1);
        memcpy(glyph, start, len);
        glyph[len] = '\0';
        x += drawText(frame, glyph, x, y, color, style) + 1 + extra;
    }
}

}  // namespace

void drawHochbahn(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color red = rgb24(textColor24(scene.settings));
    const Color thin = rgb24(kHochbahnThin), green = rgb24(kHochbahnGreen);

    frame.fillRect(0, 10, kWidth, 1, green);
    frame.fillRect(0, 22, kWidth, 1, green);

    if (scene.count > 0) {
        const DepartureView& d = scene.rows[0];
        const int lineWidth = minOf(textWidth(d.line, kWide), kMaxLineWidth);
        const int boxWidth = lineWidth + 4;
        frame.fillRect(0, 0, boxWidth, 10, rgb24(kHochbahnBox));
        drawLine(frame, d.line, 2, 1, kBlack);

        // The destination, centred in what the box leaves: bold, and a short
        // one with its letters spaced out, as on the original. Thin letters
        // only where they save a name from being cut. One that is too long
        // even for them stays bold and is cut, as the original does it
        // ("WANDSBEK-GARTENST.").
        const int left = boxWidth + 3;
        const int room = kWidth - left;
        char capitals[96];
        copyForCaps(capitals, sizeof(capitals), d.direction);
        const char* dest = capitals;
        TextStyle style = kWideBoldCaps;
        if (textWidth(dest, style) > room) dest = withoutStationMark(dest);
        if (textWidth(dest, style) > room && textWidth(dest, kWideCaps) <= room) style = kWideCaps;
        const int width = textWidth(dest, style);
        const int spaced = width + kHochbahnSpacing * (glyphCount(dest) - 1);
        if (style.bold && spaced <= room - kHochbahnSpacedMargin) {
            drawSpaced(frame, dest, left + (room - spaced) / 2, 1, red, style, kHochbahnSpacing);
        } else if (width <= room) {
            drawText(frame, dest, left + (room - width) / 2, 1, red, style);
        } else {
            drawTextFitted(frame, dest, room, left, 1, red, style);
        }

        // Only these words blink for a train that is leaving: the display
        // has nothing else to show while they are dark.
        if (!hidden(scene, d)) {
            char text[24];
            if (d.cancelled) snprintf(text, sizeof(text), "%s", kCancelled);
            else if (d.minutes < 0) snprintf(text, sizeof(text), "%s", kUnknown);
            else if (d.minutes == 0) snprintf(text, sizeof(text), "f\xC3\xA4hrt sofort");
            else if (d.minutes == 1) snprintf(text, sizeof(text), "in 1 Minute");
            else snprintf(text, sizeof(text), "in %d Minuten", d.minutes);
            drawRight(frame, text, kHochbahnTimeRight, 24, green);
        }
    }

    if (scene.count > 1) {
        const DepartureView& d = scene.rows[1];
        if (!hidden(scene, d)) {
            const int y = 13;
            const int lineWidth = drawLine(frame, d.line, 0, y, thin);
            const int timeX = drawMinutes(frame, d, kWidth, y, thin, "sofort", "Min", 3);
            drawDestination(frame, d.direction, lineWidth + 4, timeX - 3, y, thin);
        }
    }
}

// ===== vgf: Frankfurt U-Bahn =====
//
// Everything in yellow capitals: "NÄCHSTE ABFAHRT" and "MIN" in heavier
// letters on top, then two departures with their minutes as bare numbers.

namespace {

const int kVgfRowY[2] = {11, 21};

}  // namespace

void drawVgf(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color yellow = rgb24(textColor24(scene.settings));

    drawText(frame, "N\xC3\x84" "CHSTE ABFAHRT", 0, 0, yellow, kWideBold);
    drawRight(frame, "MIN", kWidth, 0, yellow, kWideBold);

    const int destX = destinationColumn(scene, kWideCaps);
    for (int i = 0; i < scene.count && i < 2; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int y = kVgfRowY[i];
        drawLine(frame, d.line, 0, y, yellow, kWideCaps);
        const int timeX = drawMinutes(frame, d, kWidth, y, yellow, nullptr, "", 0, kWideCaps);
        char capitals[96];
        copyForCaps(capitals, sizeof(capitals), d.direction);
        drawDestination(frame, capitals, destinationX(d, destX, kWideCaps), timeX - 3, y, yellow,
                        kWideCaps);
    }
}

// ===== db: Deutsche Bahn =====
//
// White on blue, and clock times instead of minutes. The next train: its
// name small, its destination big, top right the time it is due. If it is
// late, the new time stands beside that in a white box. The bottom line is
// the train after it, with the time it is now expected at.

namespace {

// The following train, in a paler white than the next one: there is no row
// to spare for a line between the two.
const uint32_t kDbFollowing = 0xA4B8E6;

// Formats the clock time `seconds` before the one the departure is expected
// at, to the minute as a timetable writes it: 12:03:20 is "12:03". Counted
// in seconds, because an expected time rarely falls on a full minute.
void formatTimeBefore(char* out, size_t size, const DepartureView& d, long long seconds) {
    long long t = ((int)d.hour % 24) * 3600LL + ((int)d.minute % 60) * 60 + (int)d.second % 60;
    t -= seconds;
    long long minutes = t / 60;
    if (t % 60 < 0) minutes--;
    minutes = ((minutes % 1440) + 1440) % 1440;
    snprintf(out, size, "%02d:%02d", (int)(minutes / 60), (int)(minutes % 60));
}

// Text in a white box that ends left of `right`: dark on light, the way the
// screens mark what has changed. `y` is the top of the text; the box is one
// LED higher and lower. Returns the x where the box starts.
//
// A clock time gets an LED more on each side of its colon: dark on light,
// the two dots would otherwise run into the digits beside them.
int drawDbBox(Frame& frame, const char* text, int right, int y, Color white, Color ground) {
    const char* colon = strchr(text, ':');
    const int width = textWidth(text, kWide) + (colon ? 2 : 0) + 4;
    frame.fillRect(right - width, y - 1, width, kGlyphHeight + 2, white);
    int x = right - width + 2;
    if (!colon) {
        drawText(frame, text, x, y, ground, kWide);
        return right - width;
    }
    char hours[8];
    size_t n = (size_t)(colon - text);
    if (n > sizeof(hours) - 1) n = sizeof(hours) - 1;
    memcpy(hours, text, n);
    hours[n] = '\0';
    x += drawText(frame, hours, x, y, ground, kWide) + 2;
    x += drawText(frame, ":", x, y, ground, kWide) + 2;
    drawText(frame, colon + 1, x, y, ground, kWide);
    return right - width;
}

// When the train is due, ending left of `right`. Returns where it starts.
int drawDbTime(Frame& frame, const DepartureView& d, int right, int y, Color white, Color ground) {
    if (d.cancelled) return drawDbBox(frame, kCancelled, right, y, white, ground);
    if (!d.hasTime) return drawMinutes(frame, d, right, y, white, "sofort", "Min", 2);

    char expected[8];
    formatTimeBefore(expected, sizeof(expected), d, 0);
    // Only a train that is a minute or more late gets the box. One that is
    // early is rare and simply shown with the time it now leaves at.
    if (d.delaySeconds < 60) return drawRight(frame, expected, right, y, white);

    // Planned time, then the new one in its box.
    char planned[8];
    formatTimeBefore(planned, sizeof(planned), d, d.delaySeconds);
    const int boxX = drawDbBox(frame, expected, right, y, white, ground);
    return drawRight(frame, planned, boxX - 3, y, white);
}

}  // namespace

void drawDb(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color white = rgb24(textColor24(scene.settings));
    const Color ground = rgb24(backgroundColor24(Style::Db));
    frame.fillRect(0, 0, kWidth, kHeight, ground);

    if (scene.count > 0 && !hidden(scene, scene.rows[0])) {
        const DepartureView& d = scene.rows[0];
        const int timeX = drawDbTime(frame, d, kWidth - 1, 1, white, ground);
        drawTextFitted(frame, d.line, minOf(kMaxLineWidth, timeX - 4 - 1), 1, 1, white, kWide);

        // The destination: big if it fits, otherwise bold, otherwise plain.
        const int room = kWidth - 2;
        const char* dest = d.direction;
        if (textWidth(dest, kBig) > room) dest = withoutStationMark(dest);
        if (textWidth(dest, kBig) <= room) {
            drawText(frame, dest, 1, 10, white, kBig);
        } else {
            const TextStyle style = textWidth(dest, kWideBold) <= room ? kWideBold : kWide;
            drawTextFitted(frame, dest, room, 1, 13, white, style);
        }
    }

    if (scene.count > 1 && !hidden(scene, scene.rows[1])) {
        const DepartureView& d = scene.rows[1];
        const int y = 25;
        char time[16];
        if (d.cancelled) snprintf(time, sizeof(time), "%s", kCancelled);
        else if (d.hasTime) formatTimeBefore(time, sizeof(time), d, 0);
        else if (d.minutes < 0) snprintf(time, sizeof(time), "%s", kUnknown);
        else if (d.minutes == 0) snprintf(time, sizeof(time), "sofort");
        else snprintf(time, sizeof(time), "%d Min", d.minutes);
        const Color pale = rgb24(kDbFollowing);
        int x = 1 + drawText(frame, time, 1, y, pale, kWide) + 4;
        x += drawLine(frame, d.line, x, y, pale) + 4;
        drawDestination(frame, d.direction, x, kListRight, y, pale);
    }
}

// ===== sbahn_berlin: S-Bahn Berlin =====
//
// White on blue. On top the next train: its line in a rounded box of the
// line's colour, the destination, and top right a big number with a small
// "min". Under a thin rule, smaller, the train after it. A train that is at
// the platform has no time, as on the original.

namespace {

// A filled box with rounded ends: `inset` LEDs are cut off each corner.
void fillPill(Frame& frame, int x, int y, int width, int height, int inset, Color color) {
    for (int r = 0; r < height; r++) {
        const int fromEdge = minOf(r, height - 1 - r);
        const int cut = fromEdge < inset ? inset - fromEdge : 0;
        frame.fillRect(x + cut, y + r, width - 2 * cut, 1, color);
    }
}

const uint32_t kSbahnRule = 0xC8CCFF;

}  // namespace

void drawSbahnBerlin(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color white = rgb24(textColor24(scene.settings));
    frame.fillRect(0, 0, kWidth, kHeight, rgb24(backgroundColor24(Style::SbahnBerlin)));
    frame.fillRect(0, 18, kWidth, 1, rgb24(kSbahnRule));

    if (scene.count > 0 && !hidden(scene, scene.rows[0])) {
        const DepartureView& d = scene.rows[0];
        const int top = 2;  // of the big number; normal-sized text sits three LEDs lower

        const uint32_t lineColor = lineColor24(d.product, d.line);
        const int lineWidth = minOf(textWidth(d.line, kWide), kMaxLineWidth);
        const int pillWidth = lineWidth + 6;
        fillPill(frame, 0, top + 1, pillWidth, 11, 2, rgb24(lineColor));
        drawLine(frame, d.line, 3, top + 3, badgeText(lineColor, white));

        // The time: a big number with a small "min" on its baseline. Words
        // and three digits in the normal size, level with the destination.
        int timeX = kWidth;
        if (d.cancelled || d.minutes < 0 || d.minutes >= 100) {
            timeX = drawMinutes(frame, d, kWidth - 1, top + 3, white, "", "min", 3);
        } else if (d.minutes > 0) {
            char number[12];
            formatNumber(number, sizeof(number), d.minutes);
            const int unitX = drawRight(frame, "min", kWidth - 1, top + 7, white);
            timeX = drawRight(frame, number, unitX - 3, top, white, kBig);
        }

        // The destination: big if it fits, otherwise bold, otherwise plain.
        const int left = pillWidth + 3;
        const int room = timeX - 3 - left;
        const char* dest = d.direction;
        if (textWidth(dest, kBig) > room) dest = withoutStationMark(dest);
        if (room > 0 && textWidth(dest, kBig) <= room) {
            drawText(frame, dest, left, top, white, kBig);
        } else if (room > 0) {
            const TextStyle style = textWidth(dest, kWideBold) <= room ? kWideBold : kWide;
            drawTextFitted(frame, dest, room, left, top + 3, white, style);
        }
    }

    if (scene.count > 1 && !hidden(scene, scene.rows[1])) {
        const DepartureView& d = scene.rows[1];
        const int y = 22;
        const uint32_t lineColor = lineColor24(d.product, d.line);
        const int lineWidth = minOf(textWidth(d.line, kWide), kMaxLineWidth);
        const int pillWidth = lineWidth + 4;
        fillPill(frame, 0, y - 1, pillWidth, 9, 1, rgb24(lineColor));
        drawLine(frame, d.line, 2, y, badgeText(lineColor, white));
        const int timeX = drawMinutes(frame, d, kWidth - 1, y, white, "", "min", 3);
        drawDestination(frame, d.direction, pillWidth + 3, timeX - 3, y, white);
    }
}

// ===== london: London Underground =====
//
// Amber. Three trains, each with its number in the order they come (while
// the panel scrolls, the top row is not number 1), "1 min" and "5 mins"
// starting in one column, no time at all for the train that is arriving, and
// centred underneath a clock in bolder digits. The original counts seconds
// too; they are left out here, because the picture stands still for a second
// or two whenever the device asks for new departures.

void drawLondon(const Scene& scene) {
    Frame& frame = scene.frame;
    const Color amber = rgb24(textColor24(scene.settings));
    const int unitX = kWidth - textWidth("mins", kWide);

    // The numbers end in one column, wide enough for the widest of them: a
    // long list that scrolls reaches two digits.
    char index[3][4];
    int indexRight = 5;
    for (int i = 0; i < scene.count && i < 3; i++) {
        const int position = scene.rows[i].position > 0 ? scene.rows[i].position : i + 1;
        formatNumber(index[i], sizeof(index[i]), position);
        indexRight = maxOf(indexRight, textWidth(index[i], kWide));
    }

    for (int i = 0; i < scene.count && i < 3; i++) {
        const DepartureView& d = scene.rows[i];
        if (hidden(scene, d)) continue;
        const int y = i * 8;
        drawRight(frame, index[i], indexRight, y, amber);

        int timeX = kWidth;
        if (d.cancelled) {
            timeX = drawRight(frame, "Cancelled", kWidth, y, amber);
        } else if (d.minutes < 0) {
            timeX = drawRight(frame, kUnknown, kWidth, y, amber);
        } else if (d.minutes > 0) {
            char number[12];
            formatNumber(number, sizeof(number), d.minutes);
            drawText(frame, d.minutes == 1 ? "min" : "mins", unitX, y, amber, kWide);
            timeX = drawRight(frame, number, unitX - 4, y, amber);
        }

        // The original has no line, only the destination close behind the
        // number, and so has a stop of a single line here. Otherwise the
        // line stands between the two.
        int x = indexRight + 3;
        if (d.line[0] && !scene.state.singleLine) {
            x += drawLine(frame, d.line, x, y, amber) + 4;
        }
        drawDestination(frame, d.direction, x, timeX - 3, y, amber);
    }

    char time[8];
    formatClock(time, sizeof(time), scene.state.clock);
    const int width = textWidth(time, kWideBold);
    drawText(frame, time, (kWidth - width) / 2, 25, amber, kWideBold);
}

}  // namespace detail
}  // namespace display
