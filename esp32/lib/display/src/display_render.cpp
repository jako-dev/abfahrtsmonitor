#include "display_render.h"

#include <stdio.h>
#include <string.h>

#include "display_internal.h"

namespace display {

namespace {

using detail::blinkOn;
using detail::isArriving;
using detail::luminance;
using detail::withoutStationMark;

const Color kWhite = rgb(255, 255, 255);
const Color kYellow = rgb(255, 204, 0);
const Color kRed = rgb(255, 0, 0);
const Color kGreen = rgb(0, 255, 0);
const Color kGrey = rgb(100, 100, 100);

bool equalsIgnoreCase(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
        a++;
        b++;
    }
    return *a == *b;
}

// ===== led_matrix: colourful, three rows =====

const int kMatrixRowHeight = 10;
const int kMatrixBadgeHeight = 9;
// Line names are short ("U7", "ICE 1578"). One of more than ten characters,
// from whatever data source, is cut so that it cannot push the destination
// and the time off the row.
const int kMatrixMaxLineWidth = detail::kMaxLineWidth;

void drawMatrixRow(Frame& frame, const DepartureView& d, int y) {
    // Line badge in the line's colour, with whichever of black and white
    // reads better on it (white on the yellow of the U4 was invisible).
    const uint32_t lineColor = lineColor24(d.product, d.line);
    int lineWidth = textWidth(d.line, kNarrow);
    if (lineWidth > kMatrixMaxLineWidth) lineWidth = kMatrixMaxLineWidth;
    const int badgeWidth = lineWidth + 3;
    frame.fillRect(0, y, badgeWidth, kMatrixBadgeHeight, rgb24(lineColor));
    drawTextFitted(frame, d.line, kMatrixMaxLineWidth, 1, y + 1,
                   luminance(lineColor) > 128 ? kBlack : kWhite, kNarrow);

    // Time, right-aligned
    char time[12];
    Color timeColor = kYellow;
    if (d.cancelled) {
        snprintf(time, sizeof(time), "X");
        timeColor = kRed;
    } else if (d.minutes < 0) {
        snprintf(time, sizeof(time), "--");
    } else if (d.minutes == 0) {
        snprintf(time, sizeof(time), "jetzt");
        timeColor = kGreen;
    } else if (d.minutes < 60) {
        snprintf(time, sizeof(time), "%d'", d.minutes);
        if (d.delaySeconds > 120) timeColor = kRed;
    } else {
        snprintf(time, sizeof(time), "%dh", d.minutes / 60);
    }
    const int timeX = kWidth - textWidth(time, kNarrow) - 1;
    drawText(frame, time, timeX, y + 1, timeColor, kNarrow);

    // The destination gets whatever is left between badge and time.
    const int destX = badgeWidth + 2;
    drawTextFitted(frame, d.direction, timeX - 2 - destX, destX, y + 1,
                   d.cancelled ? kGrey : kWhite, kNarrow);
}

// ===== The one-colour designs =====
//
// Like the displays on the platform they use one LED colour and the classic
// dot matrix font with lower case.

const char kNow[] = "sofort";
const char kUnknown[] = "--";
const int kMonoMaxLineWidth = detail::kMaxLineWidth;

// "12'" in the normal size, right-aligned so that it ends left of `right`.
// Returns the x where it starts.
int drawSmallTime(Frame& frame, const DepartureView& d, int right, int y, Color color) {
    char text[16];
    if (d.cancelled) snprintf(text, sizeof(text), "f\xC3\xA4llt aus");
    else if (d.minutes == 0) snprintf(text, sizeof(text), "%s", kNow);
    else if (d.minutes < 0) snprintf(text, sizeof(text), "%s", kUnknown);
    else snprintf(text, sizeof(text), "%d'", d.minutes);
    const int x = right - textWidth(text, kWide);
    drawText(frame, text, x, y, color, kWide);
    return x;
}

// ===== bvg_platform: one colour, two rows, big line and minutes =====

// The two departures sit at the very top and the very bottom of the panel,
// which leaves the widest possible dark band between them.
const int kPlatformBigHeight = 14;
const int kPlatformBigY[2] = {0, 18};
// Top of the first of two lines of normal-sized text in a row.
const int kPlatformTwoLineY[2] = {0, 17};
// Where the destination column starts: right of a three-character line
// ("M48", "S85") in the big font.
const int kPlatformDestX = 37;

// The time of a platform row; returns the x where it starts.
int drawPlatformTime(Frame& frame, const DepartureView& d, int row, Color color) {
    const int bigY = kPlatformBigY[row];
    const int smallY = bigY + (kPlatformBigHeight - kGlyphHeight) / 2;
    const int right = kWidth;

    if (d.cancelled) {
        // Two short lines take less of the destination's room than one long one.
        const char* top = "f\xC3\xA4llt";
        const char* bottom = "aus";
        const int topWidth = textWidth(top, kWide), bottomWidth = textWidth(bottom, kWide);
        const int y = kPlatformTwoLineY[row];
        const int left = right - topWidth;
        drawText(frame, top, left, y, color, kWide);
        // The shorter word is centred under the longer one. Right-aligned it
        // would end in the bottom right corner, which belongs to the mark
        // for old data.
        drawText(frame, bottom, left + (topWidth - bottomWidth) / 2, y + kGlyphHeight + 1, color,
                 kWide);
        return left;
    }
    // Words and three-digit minutes in the normal size, everything else big.
    if (d.minutes == 0 || d.minutes >= 100) return drawSmallTime(frame, d, right, smallY, color);

    char text[12];
    if (d.minutes < 0) snprintf(text, sizeof(text), "%s", kUnknown);
    else snprintf(text, sizeof(text), "%d", d.minutes);
    if (d.minutes < 0) {
        const int x = right - textWidth(text, kBig);
        drawText(frame, text, x, bigY, color, kBig);
        return x;
    }
    // The minute mark: a short tick after the digits, as on the real display.
    const int tickWidth = 2;
    const int x = right - tickWidth - 1 - textWidth(text, kBig);
    drawText(frame, text, x, bigY, color, kBig);
    frame.fillRect(right - tickWidth, bigY, tickWidth, 4, color);
    return x;
}

void drawPlatformRow(Frame& frame, const DepartureView& d, int row, Color color) {
    const int bigY = kPlatformBigY[row];
    const int smallY = bigY + (kPlatformBigHeight - kGlyphHeight) / 2;

    // Line: big if it fits its column, otherwise in the normal size.
    int destX = kPlatformDestX;
    if (textWidth(d.line, kBig) <= kPlatformDestX - 3) {
        drawText(frame, d.line, 0, bigY, color, kBig);
    } else {
        const int w = drawTextFitted(frame, d.line, kMonoMaxLineWidth, 0, smallY, color, kWide);
        if (w + 3 > destX) destX = w + 3;
    }

    const int timeX = drawPlatformTime(frame, d, row, color);

    // Destination: one line if it fits, otherwise without the station mark,
    // otherwise on two lines.
    const int maxWidth = timeX - 3 - destX;
    if (maxWidth <= 0) return;
    const char* dest = d.direction;
    if (textWidth(dest, kWide) > maxWidth) dest = withoutStationMark(dest);
    if (textWidth(dest, kWide) <= maxWidth) {
        drawText(frame, dest, destX, smallY, color, kWide);
        return;
    }
    char first[64];
    const char* rest = splitLine(dest, maxWidth, kWide, first, sizeof(first));
    const int y = kPlatformTwoLineY[row];
    drawText(frame, first, destX, y, color, kWide);
    drawTextFitted(frame, rest, maxWidth, destX, y + kGlyphHeight + 1, color, kWide);
}

// ===== bvg_compact: one colour, three rows =====

const int kCompactRowHeight = 10;
// Destination column: right of a three-character line.
const int kCompactDestX = 20;

void drawCompactRow(Frame& frame, const DepartureView& d, int y, Color color) {
    const int lineWidth = drawTextFitted(frame, d.line, kMonoMaxLineWidth, 0, y, color, kWide);
    const int destX = lineWidth + 3 > kCompactDestX ? lineWidth + 3 : kCompactDestX;
    const int timeX = drawSmallTime(frame, d, kWidth, y, color);

    const int maxWidth = timeX - 3 - destX;
    const char* dest = d.direction;
    if (textWidth(dest, kWide) > maxWidth) dest = withoutStationMark(dest);
    drawTextFitted(frame, dest, maxWidth, destX, y, color, kWide);
}

// The "data is old" mark: a blinking dot in the bottom right corner, the one
// place no design draws anything else.
void drawStaleMark(Frame& frame, Color color, const FrameState& state) {
    if (blinkOn(state)) frame.fillRect(kWidth - 2, kHeight - 2, 2, 2, color);
}

// The three designs made of equal rows that are drawn one by one.
void drawRows(const detail::Scene& scene) {
    const Color led = rgb24(ledColor24(scene.settings));
    for (int i = 0; i < scene.count; i++) {
        const DepartureView& d = scene.rows[i];
        // The whole row of a vehicle that is leaving blinks.
        if (scene.settings.blinkArriving && isArriving(d) && !blinkOn(scene.state)) continue;
        switch (scene.settings.style) {
            case Style::BvgPlatform:
                drawPlatformRow(scene.frame, d, i, led);
                break;
            case Style::BvgCompact:
                drawCompactRow(scene.frame, d, i * kCompactRowHeight + 2, led);
                break;
            default:
                drawMatrixRow(scene.frame, d, i * kMatrixRowHeight + 1);
                break;
        }
    }
}

}  // namespace

void renderDepartures(Frame& frame, const Settings& settings, const DepartureView* rows, int count,
                      const FrameState& state) {
    frame.clear();
    if (!rows) count = 0;
    const int visible = rowsFor(settings.style);
    if (count > visible) count = visible;
    if (count < 0) count = 0;

    // The designs work on a copy in which no string is null.
    DepartureView shown[kMaxRows];
    for (int i = 0; i < count; i++) {
        shown[i] = rows[i];
        if (!shown[i].line) shown[i].line = "";
        if (!shown[i].direction) shown[i].direction = "";
    }
    const detail::Scene scene = {frame, settings, shown, count, state};

    switch (settings.style) {
        case Style::Vrr:         detail::drawVrr(scene); break;
        case Style::Bogestra:    detail::drawBogestra(scene); break;
        case Style::Schwebebahn: detail::drawSchwebebahn(scene); break;
        case Style::Kvb:         detail::drawKvb(scene); break;
        case Style::Mvg:         detail::drawMvg(scene); break;
        case Style::Hochbahn:    detail::drawHochbahn(scene); break;
        case Style::Vgf:         detail::drawVgf(scene); break;
        case Style::Db:          detail::drawDb(scene); break;
        case Style::SbahnBerlin: detail::drawSbahnBerlin(scene); break;
        case Style::London:      detail::drawLondon(scene); break;
        default:                 drawRows(scene); break;
    }

    if (state.stale) {
        // Red on the colourful design, otherwise in the colour of the text.
        const Color mark =
            settings.style == Style::LedMatrix ? kRed : rgb24(textColor24(settings));
        drawStaleMark(frame, mark, state);
    }
}

// Up to three lines, centred in the columns from `left` on.
static void drawLines(Frame& frame, const char* const* lines, int count, Color color, int left) {
    if (!lines || count <= 0) return;
    if (count > 3) count = 3;

    // The narrow font: 25 characters fit across the panel, with up to two
    // "M" or "W" among them.
    const int pitch = kGlyphHeight + 3;
    const int blockHeight = count * pitch - 3;
    const int space = kWidth - left;
    const int maxWidth = space - 2;
    int y = (kHeight - blockHeight) / 2;
    for (int i = 0; i < count; i++, y += pitch) {
        const char* text = lines[i] ? lines[i] : "";
        int width = textWidth(text, kNarrow);
        if (width > maxWidth) width = maxWidth;
        drawTextFitted(frame, text, maxWidth, left + (space - width) / 2, y, color, kNarrow);
    }
}

void drawMessage(Frame& frame, const char* const* lines, int count, Color color) {
    frame.clear();
    drawLines(frame, lines, count, color, 0);
}

void drawQrMessage(Frame& frame, const QrCode& code, const char* const* lines, int count, Color color) {
    frame.clear();
    if (code.size == 0) {
        drawLines(frame, lines, count, color, 0);
        return;
    }
    // A reader expects dark modules on a light ground with a light margin, so
    // the ground is what is lit. The panel leaves room for a margin of one
    // and a half to five modules; four is what the standard asks for.
    frame.fillRect(0, 0, kHeight, kHeight, rgb(255, 255, 255));
    const int margin = (kHeight - code.size) / 2;
    for (int y = 0; y < code.size; y++) {
        for (int x = 0; x < code.size; x++) {
            if (code.dark(x, y)) frame.set(margin + x, margin + y, kBlack);
        }
    }
    drawLines(frame, lines, count, color, kHeight + 2);
}

void drawTestPattern(Frame& frame, int step) {
    frame.clear();
    const Color white = rgb(255, 255, 255);
    struct Fill { Color color; const char* name; };
    static const Fill kFills[] = {
        {rgb(255, 0, 0), "ROT"},
        {rgb(0, 255, 0), "GR\xC3\x9CN"},
        {rgb(0, 0, 255), "BLAU"},
        {rgb(255, 255, 255), "WEISS"},
    };
    step %= kTestPatternSteps;

    if (step == 0) {
        const char* const names[] = {"LINKS", "RECHTS"};
        const int half = kWidth / 2;
        for (int panel = 0; panel < 2; panel++) {
            const int x0 = panel * half;
            const Color color = panel == 0 ? rgb(255, 176, 0) : rgb(0, 200, 255);
            frame.fillRect(x0, 0, half, 1, color);
            frame.fillRect(x0, kHeight - 1, half, 1, color);
            frame.fillRect(x0, 0, 1, kHeight, color);
            frame.fillRect(x0 + half - 1, 0, 1, kHeight, color);
            // An arrow to the upper edge.
            for (int i = 0; i < 5; i++) frame.fillRect(x0 + 10 - i, 5 + i, 2 * i + 1, 1, color);
            frame.fillRect(x0 + 9, 10, 3, 5, color);
            drawText(frame, "OBEN", x0 + 19, 6, color, kNarrow);
            drawText(frame, names[panel], x0 + (half - textWidth(names[panel], kWide)) / 2, 20, white, kWide);
        }
        return;
    }
    if (step <= 4) {
        const Fill& fill = kFills[step - 1];
        frame.fillRect(0, 0, kWidth, kHeight, fill.color);
        // The name stands in dark letters, once on each panel.
        const int width = textWidth(fill.name, kWide);
        for (int panel = 0; panel < 2; panel++) {
            drawText(frame, fill.name, panel * kWidth / 2 + (kWidth / 2 - width) / 2, 12, kBlack, kWide);
        }
        return;
    }
    for (int y = 0; y < kHeight; y++) {
        for (int x = (y & 1); x < kWidth; x += 2) frame.set(x, y, white);
    }
}

Color messageColor(const Settings& settings) { return rgb24(textColor24(settings)); }

uint32_t lineColor24(const char* product, const char* line) {
    struct Entry { const char* name; uint32_t color; };
    static const Entry kLines[] = {
        {"u1", 0x7DAD4C}, {"u2", 0xDA421E}, {"u3", 0x007A5B}, {"u4", 0xF0D722},
        {"u5", 0x7E5330}, {"u6", 0x8C6DAB}, {"u7", 0x528DBA}, {"u8", 0x224F86},
        {"u9", 0xF3791D},
        {"s1", 0xDE4DA4}, {"s2", 0x005F27}, {"s25", 0x005F27}, {"s26", 0x005F27},
        {"s3", 0x0060AA}, {"s41", 0xA23B1E}, {"s42", 0xC26A37}, {"s45", 0xB4802F},
        {"s46", 0xB4802F}, {"s47", 0xB4802F}, {"s5", 0xFF5900}, {"s7", 0x7760B0},
        {"s75", 0x7760B0}, {"s8", 0x55A822}, {"s85", 0x55A822}, {"s9", 0x8B1C62},
    };
    static const Entry kProducts[] = {
        {"suburban", 0x008D4F}, {"subway", 0x0060AA}, {"tram", 0xBE1414}, {"bus", 0x9B2790},
        {"ferry", 0x0089B4},    {"express", 0x646464}, {"regional", 0xE30613},
    };
    if (line) {
        for (const Entry& e : kLines) {
            if (equalsIgnoreCase(line, e.name)) return e.color;
        }
    }
    if (product) {
        for (const Entry& e : kProducts) {
            if (strcmp(product, e.name) == 0) return e.color;
        }
    }
    return 0xFFCC00;
}

uint32_t lineColorMvg24(const char* product, const char* line) {
    struct Entry { const char* name; uint32_t color; };
    // U7 and U8 have two colours each on the network map; the first is used.
    static const Entry kLines[] = {
        {"u1", 0x52822F}, {"u2", 0xC20831}, {"u3", 0xEC6725}, {"u4", 0x00A984},
        {"u5", 0xBC7A00}, {"u6", 0x0065AE}, {"u7", 0x52822F}, {"u8", 0xC20831},
    };
    if (line) {
        for (const Entry& e : kLines) {
            if (equalsIgnoreCase(line, e.name)) return e.color;
        }
    }
    return lineColor24(product, nullptr);
}

}  // namespace display
