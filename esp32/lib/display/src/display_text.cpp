#include "display_text.h"

#include "core_text.h"

namespace display {

namespace {

// One byte per column, bit 0 is the top row.

// Narrow font, ASCII 32..90. Its "M" and "W" are not in here: three strokes do
// not fit into four columns, so plainShapeOf() takes those two from the wide font.
const int kNarrowColumns = 4;
const uint8_t kNarrowFont[][kNarrowColumns] = {
    {0x00, 0x00, 0x00, 0x00},  // Space
    {0x00, 0x5F, 0x00, 0x00},  // !
    {0x07, 0x00, 0x07, 0x00},  // "
    {0x14, 0x7F, 0x14, 0x7F},  // #
    {0x24, 0x2A, 0x7F, 0x2A},  // $
    {0x23, 0x08, 0x64, 0x62},  // %
    {0x36, 0x49, 0x55, 0x22},  // &
    {0x00, 0x03, 0x00, 0x00},  // '
    {0x00, 0x1C, 0x22, 0x41},  // (
    {0x41, 0x22, 0x1C, 0x00},  // )
    {0x14, 0x3E, 0x14, 0x00},  // *
    {0x08, 0x3E, 0x08, 0x00},  // +
    {0x00, 0x50, 0x30, 0x00},  // ,
    {0x08, 0x08, 0x08, 0x08},  // -
    {0x00, 0x60, 0x60, 0x00},  // .
    {0x20, 0x10, 0x08, 0x04},  // /
    {0x3E, 0x51, 0x45, 0x3E},  // 0
    {0x42, 0x7F, 0x40, 0x00},  // 1
    {0x62, 0x51, 0x49, 0x46},  // 2
    {0x21, 0x45, 0x4B, 0x31},  // 3
    {0x18, 0x14, 0x7F, 0x10},  // 4
    {0x27, 0x45, 0x45, 0x39},  // 5
    {0x3C, 0x4A, 0x49, 0x30},  // 6
    {0x01, 0x71, 0x09, 0x07},  // 7
    {0x36, 0x49, 0x49, 0x36},  // 8
    {0x06, 0x49, 0x29, 0x1E},  // 9
    {0x00, 0x36, 0x36, 0x00},  // :
    {0x00, 0x56, 0x36, 0x00},  // ;
    {0x08, 0x14, 0x22, 0x41},  // <
    {0x14, 0x14, 0x14, 0x14},  // =
    {0x41, 0x22, 0x14, 0x08},  // >
    {0x02, 0x51, 0x09, 0x06},  // ?
    {0x3E, 0x5D, 0x55, 0x1E},  // @
    {0x7E, 0x11, 0x11, 0x7E},  // A
    {0x7F, 0x49, 0x49, 0x36},  // B
    {0x3E, 0x41, 0x41, 0x22},  // C
    {0x7F, 0x41, 0x22, 0x1C},  // D
    {0x7F, 0x49, 0x49, 0x41},  // E
    {0x7F, 0x09, 0x09, 0x01},  // F
    {0x3E, 0x41, 0x49, 0x7A},  // G
    {0x7F, 0x08, 0x08, 0x7F},  // H
    {0x41, 0x7F, 0x41, 0x00},  // I
    {0x20, 0x40, 0x41, 0x3F},  // J
    {0x7F, 0x08, 0x14, 0x63},  // K
    {0x7F, 0x40, 0x40, 0x40},  // L
    {0x00, 0x00, 0x00, 0x00},  // M, see above
    {0x7F, 0x06, 0x18, 0x7F},  // N, steep, or it reads as an "H"
    {0x3E, 0x41, 0x41, 0x3E},  // O
    {0x7F, 0x09, 0x09, 0x06},  // P
    {0x3E, 0x41, 0x21, 0x5E},  // Q
    {0x7F, 0x09, 0x19, 0x66},  // R
    {0x46, 0x49, 0x49, 0x31},  // S
    {0x01, 0x7F, 0x01, 0x01},  // T
    {0x3F, 0x40, 0x40, 0x3F},  // U
    {0x1F, 0x60, 0x60, 0x1F},  // V
    {0x00, 0x00, 0x00, 0x00},  // W, see above
    {0x63, 0x14, 0x14, 0x63},  // X
    {0x07, 0x78, 0x08, 0x07},  // Y
    {0x61, 0x51, 0x49, 0x47},  // Z
};
const int kNarrowFirst = 32;
const int kNarrowCount = (int)(sizeof(kNarrowFont) / sizeof(kNarrowFont[0]));
static_assert(kNarrowCount == 59, "narrow font covers ASCII 32..90");

// Wide font, ASCII 32..122. The glyphs of the web app's LED view; only the
// "g" is drawn at the height of the other lower case letters, because the
// original one reads as a "9" on the matrix.
const int kWideColumns = 5;
const uint8_t kWideFont[][kWideColumns] = {
    {0x00, 0x00, 0x00, 0x00, 0x00},  // Space
    {0x00, 0x00, 0x5F, 0x00, 0x00},  // !
    {0x00, 0x07, 0x00, 0x07, 0x00},  // "
    {0x14, 0x7F, 0x14, 0x7F, 0x14},  // #
    {0x24, 0x2A, 0x7F, 0x2A, 0x12},  // $
    {0x23, 0x13, 0x08, 0x64, 0x62},  // %
    {0x36, 0x49, 0x55, 0x22, 0x50},  // &
    {0x00, 0x05, 0x03, 0x00, 0x00},  // '
    {0x00, 0x1C, 0x22, 0x41, 0x00},  // (
    {0x00, 0x41, 0x22, 0x1C, 0x00},  // )
    {0x14, 0x08, 0x3E, 0x08, 0x14},  // *
    {0x08, 0x08, 0x3E, 0x08, 0x08},  // +
    {0x00, 0x50, 0x30, 0x00, 0x00},  // ,
    {0x08, 0x08, 0x08, 0x08, 0x08},  // -
    {0x00, 0x60, 0x60, 0x00, 0x00},  // .
    {0x20, 0x10, 0x08, 0x04, 0x02},  // /
    {0x3E, 0x51, 0x49, 0x45, 0x3E},  // 0
    {0x00, 0x42, 0x7F, 0x40, 0x00},  // 1
    {0x42, 0x61, 0x51, 0x49, 0x46},  // 2
    {0x21, 0x41, 0x45, 0x4B, 0x31},  // 3
    {0x18, 0x14, 0x12, 0x7F, 0x10},  // 4
    {0x27, 0x45, 0x45, 0x45, 0x39},  // 5
    {0x3C, 0x4A, 0x49, 0x49, 0x30},  // 6
    {0x01, 0x71, 0x09, 0x05, 0x03},  // 7
    {0x36, 0x49, 0x49, 0x49, 0x36},  // 8
    {0x06, 0x49, 0x49, 0x29, 0x1E},  // 9
    {0x00, 0x36, 0x36, 0x00, 0x00},  // :
    {0x00, 0x56, 0x36, 0x00, 0x00},  // ;
    {0x08, 0x14, 0x22, 0x41, 0x00},  // <
    {0x14, 0x14, 0x14, 0x14, 0x14},  // =
    {0x00, 0x41, 0x22, 0x14, 0x08},  // >
    {0x02, 0x01, 0x51, 0x09, 0x06},  // ?
    {0x3E, 0x41, 0x5D, 0x55, 0x1E},  // @
    {0x7E, 0x11, 0x11, 0x11, 0x7E},  // A
    {0x7F, 0x49, 0x49, 0x49, 0x36},  // B
    {0x3E, 0x41, 0x41, 0x41, 0x22},  // C
    {0x7F, 0x41, 0x41, 0x22, 0x1C},  // D
    {0x7F, 0x49, 0x49, 0x49, 0x41},  // E
    {0x7F, 0x09, 0x09, 0x09, 0x01},  // F
    {0x3E, 0x41, 0x49, 0x49, 0x7A},  // G
    {0x7F, 0x08, 0x08, 0x08, 0x7F},  // H
    {0x00, 0x41, 0x7F, 0x41, 0x00},  // I
    {0x20, 0x40, 0x41, 0x3F, 0x01},  // J
    {0x7F, 0x08, 0x14, 0x22, 0x41},  // K
    {0x7F, 0x40, 0x40, 0x40, 0x40},  // L
    {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // M
    {0x7F, 0x04, 0x08, 0x10, 0x7F},  // N
    {0x3E, 0x41, 0x41, 0x41, 0x3E},  // O
    {0x7F, 0x09, 0x09, 0x09, 0x06},  // P
    {0x3E, 0x41, 0x51, 0x21, 0x5E},  // Q
    {0x7F, 0x09, 0x19, 0x29, 0x46},  // R
    {0x46, 0x49, 0x49, 0x49, 0x31},  // S
    {0x01, 0x01, 0x7F, 0x01, 0x01},  // T
    {0x3F, 0x40, 0x40, 0x40, 0x3F},  // U
    {0x1F, 0x20, 0x40, 0x20, 0x1F},  // V
    {0x3F, 0x40, 0x38, 0x40, 0x3F},  // W
    {0x63, 0x14, 0x08, 0x14, 0x63},  // X
    {0x07, 0x08, 0x70, 0x08, 0x07},  // Y
    {0x61, 0x51, 0x49, 0x45, 0x43},  // Z
    {0x00, 0x7F, 0x41, 0x41, 0x00},  // [
    {0x02, 0x04, 0x08, 0x10, 0x20},  // backslash
    {0x00, 0x41, 0x41, 0x7F, 0x00},  // ]
    {0x04, 0x02, 0x01, 0x02, 0x04},  // ^
    {0x40, 0x40, 0x40, 0x40, 0x40},  // _
    {0x00, 0x01, 0x02, 0x04, 0x00},  // `
    {0x20, 0x54, 0x54, 0x54, 0x78},  // a
    {0x7F, 0x48, 0x44, 0x44, 0x38},  // b
    {0x38, 0x44, 0x44, 0x44, 0x20},  // c
    {0x38, 0x44, 0x44, 0x48, 0x7F},  // d
    {0x38, 0x54, 0x54, 0x54, 0x18},  // e
    {0x08, 0x7E, 0x09, 0x01, 0x02},  // f
    {0x08, 0x54, 0x54, 0x54, 0x3C},  // g
    {0x7F, 0x08, 0x04, 0x04, 0x78},  // h
    {0x00, 0x44, 0x7D, 0x40, 0x00},  // i
    {0x20, 0x40, 0x44, 0x3D, 0x00},  // j
    {0x7F, 0x10, 0x28, 0x44, 0x00},  // k
    {0x00, 0x41, 0x7F, 0x40, 0x00},  // l
    {0x7C, 0x04, 0x18, 0x04, 0x78},  // m
    {0x7C, 0x08, 0x04, 0x04, 0x78},  // n
    {0x38, 0x44, 0x44, 0x44, 0x38},  // o
    {0x7C, 0x14, 0x14, 0x14, 0x08},  // p
    {0x08, 0x14, 0x14, 0x18, 0x7C},  // q
    {0x7C, 0x08, 0x04, 0x04, 0x08},  // r
    {0x48, 0x54, 0x54, 0x54, 0x20},  // s
    {0x04, 0x3F, 0x44, 0x40, 0x20},  // t
    {0x3C, 0x40, 0x40, 0x20, 0x7C},  // u
    {0x1C, 0x20, 0x40, 0x20, 0x1C},  // v
    {0x3C, 0x40, 0x30, 0x40, 0x3C},  // w
    {0x44, 0x28, 0x10, 0x28, 0x44},  // x
    {0x0C, 0x50, 0x50, 0x50, 0x3C},  // y
    {0x44, 0x64, 0x54, 0x4C, 0x44},  // z
};
const int kWideFirst = 32;
const int kWideCount = (int)(sizeof(kWideFont) / sizeof(kWideFont[0]));
static_assert(kWideCount == 91, "wide font covers ASCII 32..122");

// The bold letters that are drawn by hand. Bold is a glyph drawn twice, one
// LED apart, which fills the gaps between the three strokes of these: an "m"
// became an "n" and a "W" a block. With gaps they need two LEDs more.
const int kBoldColumns = 8;
struct BoldGlyph {
    char letter;
    uint8_t columns[kBoldColumns];
};
const BoldGlyph kWideBoldGlyphs[] = {
    {'M', {0x7F, 0x7F, 0x06, 0x0C, 0x0C, 0x06, 0x7F, 0x7F}},
    {'W', {0x3F, 0x7F, 0x60, 0x3C, 0x3C, 0x60, 0x7F, 0x3F}},
    {'m', {0x7C, 0x7C, 0x04, 0x3C, 0x3C, 0x04, 0x7C, 0x78}},
    {'w', {0x3C, 0x7C, 0x60, 0x38, 0x38, 0x60, 0x7C, 0x3C}},
};

// The umlauts of the wide font, in the order of kGlyphAe..kGlyphEszett.
const uint8_t kWideUmlauts[][kWideColumns] = {
    {0x7D, 0x12, 0x12, 0x12, 0x7D},  // Ä
    {0x3D, 0x42, 0x42, 0x42, 0x3D},  // Ö
    {0x3D, 0x40, 0x40, 0x40, 0x3D},  // Ü
    {0x20, 0x55, 0x54, 0x55, 0x78},  // ä
    {0x38, 0x45, 0x44, 0x45, 0x38},  // ö
    {0x3C, 0x41, 0x40, 0x21, 0x7C},  // ü
    {0x7E, 0x01, 0x49, 0x49, 0x36},  // ß
};
const int kUmlautCount = (int)(sizeof(kWideUmlauts) / sizeof(kWideUmlauts[0]));
// What the narrow font, which has no umlauts, draws instead.
const char kUmlautBase[] = "AOUAOUS";
static_assert(sizeof(kUmlautBase) - 1 == (size_t)kUmlautCount, "one base letter per umlaut");

// A blank in the wide font: narrower than a letter, as in any proportional font.
const int kWideSpace = 3;

inline bool isContinuation(char c) { return ((uint8_t)c & 0xC0) == 0x80; }

Glyph foldCodePoint(uint32_t cp) {
    // The letters the wide font has a glyph of its own for.
    switch (cp) {
        case 0x00C4: return kGlyphAe;
        case 0x00D6: return kGlyphOe;
        case 0x00DC: return kGlyphUe;
        case 0x00E4: return kGlyphAeSmall;
        case 0x00F6: return kGlyphOeSmall;
        case 0x00FC: return kGlyphUeSmall;
        case 0x00DF: return kGlyphEszett;
        default: break;
    }
    // Everything else as its nearest ASCII character: accented letters lose
    // the accent, typographic dashes and quotes become plain ones, so names
    // from all over Europe stay readable. '?' for what has no stand-in.
    return (Glyph)(uint8_t)core::foldToAscii(cp);
}

inline int scaleOf(TextStyle style) { return style.scale == 2 ? 2 : 1; }

// Where a glyph's columns are and how many of them it takes.
struct Shape {
    const uint8_t* columns;  // nullptr: nothing to draw, just leave the width blank
    int width;               // in font pixels, before scaling
    // Bold: how much further right the glyph is drawn a second time, in LEDs.
    // 0 is not bold, or drawn bold by hand.
    int smear;
};

Shape plainShapeOf(Glyph g, Font font) {
    if (font == Font::Narrow) {
        if (g >= kGlyphAe && g < kGlyphAe + kUmlautCount) g = (Glyph)kUmlautBase[g - kGlyphAe];
        if (g >= 'a' && g <= 'z') g = (Glyph)(g - 'a' + 'A');
        if (g == 'M' || g == 'W') return {kWideFont[g - kWideFirst], kWideColumns, 0};
        const int idx = (int)g - kNarrowFirst;
        if (idx < 0 || idx >= kNarrowCount) return {nullptr, kNarrowColumns, 0};
        return {kNarrowFont[idx], kNarrowColumns, 0};
    }

    const uint8_t* columns = nullptr;
    if (g >= kGlyphAe && g < kGlyphAe + kUmlautCount) {
        columns = kWideUmlauts[g - kGlyphAe];
    } else {
        const int idx = (int)g - kWideFirst;
        if (idx >= 0 && idx < kWideCount) columns = kWideFont[idx];
    }
    if (!columns) return {nullptr, kWideSpace, 0};

    // Proportional: drop the empty columns left and right of the glyph.
    int first = 0, last = kWideColumns - 1;
    while (first <= last && columns[first] == 0) first++;
    while (last >= first && columns[last] == 0) last--;
    if (first > last) return {nullptr, kWideSpace, 0};  // a space
    return {columns + first, last - first + 1, 0};
}

inline bool lit(const Shape& shape, int c, int r) {
    if (c < 0 || c >= shape.width || r < 0 || r >= kGlyphHeight) return false;
    return (shape.columns[c] >> r) & 1;
}

// What a style draws for a glyph: its capital, for a style in capitals.
inline Glyph styled(Glyph g, TextStyle style) {
    if (!style.caps) return g;
    if (g >= 'a' && g <= 'z') return (Glyph)(g - 'a' + 'A');
    if (g >= kGlyphAeSmall && g <= kGlyphUeSmall) return (Glyph)(g - kGlyphAeSmall + kGlyphAe);
    return g;
}

Shape shapeOf(Glyph g, TextStyle style) {
    g = styled(g, style);
    if (style.bold && style.font == Font::Wide && scaleOf(style) == 1) {
        for (const BoldGlyph& bold : kWideBoldGlyphs) {
            if (g == (Glyph)bold.letter) return {bold.columns, kBoldColumns, 0};
        }
    }
    Shape shape = plainShapeOf(g, style.font);
    if (style.bold) shape.smear = 1;
    return shape;
}

int drawGlyphOnce(Frame& frame, const Shape& shape, int x, int y, Color color, int scale);

// Draws one glyph and returns its width in LEDs.
int drawGlyph(Frame& frame, Glyph g, int x, int y, Color color, TextStyle style) {
    const Shape shape = shapeOf(g, style);
    const int scale = scaleOf(style);
    if (!shape.columns) return shape.width * scale + shape.smear;
    if (shape.smear) drawGlyphOnce(frame, shape, x + shape.smear, y, color, scale);
    return drawGlyphOnce(frame, shape, x, y, color, scale) + shape.smear;
}

int drawGlyphOnce(Frame& frame, const Shape& shape, int x, int y, Color color, int scale) {

    for (int r = 0; r < kGlyphHeight; r++) {
        for (int c = 0; c < shape.width; c++) {
            const bool p = lit(shape, c, r);
            if (scale == 1) {
                if (p) frame.set(x + c, y + r, color);
                continue;
            }
            // Doubling with the Scale2x (EPX) rule: where two neighbours
            // meet at a corner the corner pixel takes their value, which
            // turns the staircases of a plainly doubled glyph into diagonals.
            const bool up = lit(shape, c, r - 1), down = lit(shape, c, r + 1);
            const bool left = lit(shape, c - 1, r), right = lit(shape, c + 1, r);
            const bool tl = (left == up && left != down && up != right) ? up : p;
            const bool tr = (up == right && up != left && right != down) ? right : p;
            const bool bl = (down == left && down != right && left != up) ? left : p;
            const bool br = (right == down && right != up && down != left) ? down : p;
            if (tl) frame.set(x + 2 * c, y + 2 * r, color);
            if (tr) frame.set(x + 2 * c + 1, y + 2 * r, color);
            if (bl) frame.set(x + 2 * c, y + 2 * r + 1, color);
            if (br) frame.set(x + 2 * c + 1, y + 2 * r + 1, color);
        }
    }
    return shape.width * scale;
}

inline int glyphWidth(Glyph g, TextStyle style) {
    const Shape shape = shapeOf(g, style);
    return shape.width * scaleOf(style) + shape.smear;
}

// The gap between two glyphs is as wide as one font pixel.
inline int gapOf(TextStyle style) { return scaleOf(style); }

// Draws the bytes [text, end) and returns the width.
int drawRange(Frame& frame, const char* text, const char* end, int x, int y, Color color,
              TextStyle style) {
    int width = 0;
    while (text < end && *text) {
        if (width > 0) width += gapOf(style);
        width += drawGlyph(frame, nextGlyph(text), x + width, y, color, style);
    }
    return width;
}

}  // namespace

Glyph nextGlyph(const char*& p) {
    const uint8_t c = (uint8_t)*p++;
    if (c < 0x80) return c;

    // Expected number of continuation bytes for this lead byte.
    int extra;
    uint32_t cp;
    if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
    else {
        // A stray continuation byte or an invalid lead byte: swallow the
        // rest of the broken sequence so it draws as a single "?".
        while (isContinuation(*p)) p++;
        return '?';
    }

    for (int i = 0; i < extra; i++) {
        if (!isContinuation(*p)) return '?';  // truncated sequence (or NUL)
        cp = (cp << 6) | ((uint8_t)*p++ & 0x3F);
    }
    return foldCodePoint(cp);
}

int glyphCount(const char* text) {
    int n = 0;
    while (*text) { nextGlyph(text); n++; }
    return n;
}

int textHeight(TextStyle style) { return kGlyphHeight * scaleOf(style); }

int textWidth(const char* text, TextStyle style) {
    int width = 0;
    while (*text) {
        if (width > 0) width += gapOf(style);
        width += glyphWidth(nextGlyph(text), style);
    }
    return width;
}

int drawText(Frame& frame, const char* text, int x, int y, Color color, TextStyle style) {
    return drawRange(frame, text, text + strlen(text), x, y, color, style);
}

int drawTextFitted(Frame& frame, const char* text, int maxWidth, int x, int y, Color color,
                   TextStyle style) {
    if (maxWidth <= 0) return 0;
    if (textWidth(text, style) <= maxWidth) return drawText(frame, text, x, y, color, style);

    // Find the longest beginning that still leaves room for the ".".
    const int dotWidth = glyphWidth('.', style);
    const char* cut = text;  // draw [text, cut)
    int cutWidth = 0;
    int width = 0;
    const char* p = text;
    while (*p) {
        const Glyph g = nextGlyph(p);
        const int next = width + (width > 0 ? gapOf(style) : 0) + glyphWidth(g, style);
        if (next + gapOf(style) + dotWidth > maxWidth) break;
        width = next;
        // Never end on a blank: "Rathaus ." reads worse than "Rathaus."
        if (g != ' ') { cut = p; cutWidth = width; }
    }
    if (cut == text) {
        if (dotWidth > maxWidth) return 0;
        return drawGlyph(frame, '.', x, y, color, style);
    }
    drawRange(frame, text, cut, x, y, color, style);
    const int dotX = x + cutWidth + gapOf(style);
    return cutWidth + gapOf(style) + drawGlyph(frame, '.', dotX, y, color, style);
}

const char* splitLine(const char* text, int maxWidth, TextStyle style, char* first,
                      size_t firstSize) {
    if (firstSize == 0) return text;

    const char* p = text;
    const char* breakEnd = nullptr;   // the first line ends here (exclusive) ...
    const char* breakNext = nullptr;  // ... and the second line starts here
    const char* fitEnd = text;        // end of the longest beginning that fits
    int width = 0;
    bool overflow = false;
    while (*p) {
        const char* before = p;
        const Glyph g = nextGlyph(p);
        if (g == ' ' && before != text) {
            breakEnd = before;
            breakNext = p;
        }
        const int next = width + (width > 0 ? gapOf(style) : 0) + glyphWidth(g, style);
        if (next > maxWidth) {
            overflow = true;
            break;
        }
        width = next;
        fitEnd = p;
        if ((g == '-' || g == '/') && *p) {
            breakEnd = p;
            breakNext = p;
        }
    }

    const char* end;
    const char* rest;
    if (!overflow) {
        end = p;  // everything fits into the first line
        rest = p;
    } else if (breakEnd) {
        end = breakEnd;  // between words, or after "-" or "/"
        rest = breakNext;
    } else {
        // One long word: fill the first line and carry on in the second.
        // Always take at least one glyph, so the rest gets shorter.
        if (fitEnd == text) nextGlyph(fitEnd);
        end = fitEnd;
        rest = fitEnd;
    }
    while (*rest == ' ') rest++;

    size_t len = (size_t)(end - text);
    if (len > firstSize - 1) {
        len = firstSize - 1;
        while (len > 0 && isContinuation(text[len])) len--;  // stay on a glyph boundary
    }
    while (len > 0 && text[len - 1] == ' ') len--;
    memcpy(first, text, len);
    first[len] = '\0';
    return rest;
}

}  // namespace display
