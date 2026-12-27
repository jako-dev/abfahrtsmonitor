// Host-side unit tests for the drawing code in lib/display.
// Run with:  pio test -e native
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <unity.h>

#include "core_dimming.h"
#include "display.h"

using namespace display;

void setUp() {}
void tearDown() {}

// ===== helpers =====

static int litPixels(const Frame& f) {
    int n = 0;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++)
            if (f.get(x, y) != kBlack) n++;
    return n;
}

static bool columnLit(const Frame& f, int x) {
    for (int y = 0; y < kHeight; y++)
        if (f.get(x, y) != kBlack) return true;
    return false;
}

static bool rowLit(const Frame& f, int y) {
    for (int x = 0; x < kWidth; x++)
        if (f.get(x, y) != kBlack) return true;
    return false;
}

// Rightmost lit column, or -1.
static int rightEdge(const Frame& f) {
    for (int x = kWidth - 1; x >= 0; x--)
        if (columnLit(f, x)) return x;
    return -1;
}

static int leftEdge(const Frame& f) {
    for (int x = 0; x < kWidth; x++)
        if (columnLit(f, x)) return x;
    return -1;
}

static bool sameFrame(const Frame& a, const Frame& b) {
    return memcmp(a.data(), b.data(), Frame::kBytes) == 0;
}

static bool hasColor(const Frame& f, Color c) {
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++)
            if (f.get(x, y) == c) return true;
    return false;
}

static Glyph glyphOf(const char* text) {
    const char* p = text;
    return nextGlyph(p);
}

static DepartureView dep(const char* line, const char* direction, int minutes,
                         const char* product = "subway") {
    DepartureView d;
    d.line = line;
    d.direction = direction;
    d.product = product;
    d.minutes = minutes;
    d.delaySeconds = 0;
    d.cancelled = false;
    return d;
}

static Settings settingsFor(Style style, Theme theme = Theme::Bvg) {
    Settings s;
    s.style = style;
    s.theme = theme;
    return s;
}

// Time zero (everything that blinks is lit), fresh data, clock not set.
static const FrameState kIdle = {0, false};

// The designs of the first hour, and the ones modelled on the displays of
// other networks.
static const Style kClassicStyles[] = {Style::LedMatrix, Style::BvgPlatform, Style::BvgCompact};
static const Style kNetworkStyles[] = {Style::Vrr,      Style::Bogestra, Style::Schwebebahn,
                                       Style::Kvb,      Style::Mvg,      Style::Hochbahn,
                                       Style::Vgf,      Style::Db,       Style::SbahnBerlin,
                                       Style::London};
static const Style kAllStyles[] = {Style::LedMatrix, Style::BvgPlatform, Style::BvgCompact,
                                   Style::Vrr,       Style::Bogestra,    Style::Schwebebahn,
                                   Style::Kvb,       Style::Mvg,         Style::Hochbahn,
                                   Style::Vgf,       Style::Db,          Style::SbahnBerlin,
                                   Style::London};

// What an LED shows where a design draws nothing: dark, or the design's
// background colour.
static Color paperOf(Style style) {
    return rgb24(backgroundColor24(style));
}

// LEDs that show something other than the design's background.
static int inkPixels(const Frame& f, Style style) {
    const Color paper = paperOf(style);
    int n = 0;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++)
            if (f.get(x, y) != paper) n++;
    return n;
}

static int differingPixels(const Frame& a, const Frame& b) {
    int n = 0;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++)
            if (a.get(x, y) != b.get(x, y)) n++;
    return n;
}

// Looks for `text` the way a design draws it: all of its LEDs in one colour,
// none of the LEDs between them in that colour, and two columns either side
// of it free of that colour, so that "5 Min" is not found in "15 Min". Finds
// light text on a dark panel as well as dark text on a light box. Searches
// the rows from `minY` up to, not including, `maxY`.
struct Found {
    bool found = false;
    int x = 0, y = 0;
    Color ink = kBlack;
    explicit operator bool() const { return found; }
};

static Found findShape(const Frame& f, const Frame& alone, int width, int height, int minY,
                       int maxY) {
    Found result;
    if (width <= 0 || width > kWidth) return result;
    for (int y0 = minY; y0 + height <= maxY; y0++) {
        for (int x0 = 0; x0 + width <= kWidth; x0++) {
            bool match = true, haveInk = false;
            Color ink = kBlack;
            for (int y = 0; y < height && match; y++) {
                for (int x = 0; x < width && match; x++) {
                    if (alone.get(x, y) == kBlack) continue;
                    const Color c = f.get(x0 + x, y0 + y);
                    if (!haveInk) {
                        ink = c;
                        haveInk = true;
                    } else if (c != ink) {
                        match = false;
                    }
                }
            }
            if (!match || !haveInk) continue;
            for (int y = 0; y < height && match; y++) {
                for (int x = -2; x < width + 2 && match; x++) {
                    const bool inside = x >= 0 && x < width;
                    if (inside && alone.get(x, y) != kBlack) continue;
                    if (x0 + x < 0 || x0 + x >= kWidth) continue;
                    if (f.get(x0 + x, y0 + y) == ink) match = false;
                }
            }
            if (!match) continue;
            result.found = true;
            result.x = x0;
            result.y = y0;
            result.ink = ink;
            return result;
        }
    }
    return result;
}

static Found findText(const Frame& f, const char* text, TextStyle style, int minY = 0,
                      int maxY = kHeight) {
    Frame alone;
    const int width = drawText(alone, text, 0, 0, 0xFFFF, style);
    return findShape(f, alone, width, textHeight(style), minY, maxY);
}

// A clock time the way `db` writes it in its white box: an LED more on each
// side of the colon than the font leaves. `x` is where the hours start.
static Found findBoxedTime(const Frame& f, const char* hours, const char* minutes, int minY = 0,
                           int maxY = kHeight) {
    Frame alone;
    int width = drawText(alone, hours, 0, 0, 0xFFFF, kWide) + 2;
    width += drawText(alone, ":", width, 0, 0xFFFF, kWide) + 2;
    width += drawText(alone, minutes, width, 0, 0xFFFF, kWide);
    return findShape(f, alone, width, textHeight(kWide), minY, maxY);
}

// The same, for a text that has to be there.
static Found mustFind(const Frame& f, const char* text, TextStyle style, int minY = 0,
                      int maxY = kHeight) {
    const Found result = findText(f, text, style, minY, maxY);
    TEST_ASSERT_TRUE_MESSAGE(result.found, text);
    return result;
}

// The colour most LEDs of the rows y0..y1 have: what the text there stands on.
static Color paperOfRows(const Frame& f, int y0, int y1) {
    std::vector<std::pair<Color, int>> counts;
    for (int y = y0; y <= y1; y++) {
        for (int x = 0; x < kWidth; x++) {
            const Color c = f.get(x, y);
            bool known = false;
            for (auto& entry : counts) {
                if (entry.first == c) {
                    entry.second++;
                    known = true;
                    break;
                }
            }
            if (!known) counts.push_back({c, 1});
        }
    }
    Color best = kBlack;
    int most = -1;
    for (const auto& entry : counts) {
        if (entry.second > most) {
            most = entry.second;
            best = entry.first;
        }
    }
    return best;
}

// A departure with the clock time it is expected at.
static DepartureView depAt(const char* line, const char* direction, int minutes, int hour,
                           int minute, const char* product = "subway") {
    DepartureView d = dep(line, direction, minutes, product);
    d.hasTime = true;
    d.hour = (uint8_t)hour;
    d.minute = (uint8_t)minute;
    return d;
}

// A frame state whose clock is set. 2019-01-13 was a Sunday.
static FrameState clockAt(int hour, int minute, uint32_t nowMs = 0, int weekday = 0, int day = 13,
                          int month = 1, int year = 2019) {
    FrameState state;
    state.nowMs = nowMs;
    state.clock.valid = true;
    state.clock.hour = (uint8_t)hour;
    state.clock.minute = (uint8_t)minute;
    state.clock.weekday = (uint8_t)weekday;
    state.clock.day = (uint8_t)day;
    state.clock.month = (uint8_t)month;
    state.clock.year = (uint16_t)year;
    return state;
}

// The colon of the Wuppertal design's clock blinks whatever the settings
// say. Dark here, so that two pictures can be compared apart from it.
static void darkenClockColon(Frame& f, Style style) {
    if (style == Style::Schwebebahn) f.fillRect(114, 13, 2, 6, kBlack);
}

// Destinations of every width from 13 to 120 columns, so that every line
// and time meets one that just fits and one that just does not. In the wide
// font "W" takes 5 columns, "'" 2 and "!" 1, each followed by one dark
// column.
static std::vector<std::string> destinationsOfEveryWidth() {
    std::vector<std::string> directions;
    for (int width = 13; width <= 120; width++) {
        std::string text = "W";
        int rest = width - 11;  // what goes between the first and the last "W"
        while (rest >= 6 && rest != 7) { text += "W"; rest -= 6; }
        while (rest >= 3 && rest != 4) { text += "'"; rest -= 3; }
        while (rest >= 2) { text += "!"; rest -= 2; }
        text += "W";
        TEST_ASSERT_EQUAL_INT(width, textWidth(text.c_str(), kWide));
        directions.push_back(text);
    }
    return directions;
}
static const Theme kAllThemes[] = {Theme::Bvg,  Theme::BvgWhite, Theme::Amber,
                                   Theme::Red, Theme::Green,    Theme::Custom};

// ===== frame =====

static void test_frame_ignores_out_of_range() {
    Frame f;
    f.set(-1, 0, 0xFFFF);
    f.set(0, -1, 0xFFFF);
    f.set(kWidth, 0, 0xFFFF);
    f.set(0, kHeight, 0xFFFF);
    f.fillRect(-5, -5, 3, 3, 0xFFFF);
    f.fillRect(kWidth, kHeight, 10, 10, 0xFFFF);
    TEST_ASSERT_EQUAL_INT(0, litPixels(f));
    TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(-1, -1));
    TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(kWidth, kHeight));
}

static void test_frame_fill_rect_is_clipped() {
    Frame f;
    f.fillRect(kWidth - 2, kHeight - 2, 10, 10, 0x1234);
    TEST_ASSERT_EQUAL_INT(4, litPixels(f));
    TEST_ASSERT_EQUAL_HEX16(0x1234, f.get(kWidth - 1, kHeight - 1));
}

static void test_colour_conversion() {
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, rgb(255, 255, 255));
    TEST_ASSERT_EQUAL_HEX16(0xF800, rgb(255, 0, 0));
    TEST_ASSERT_EQUAL_HEX16(0x07E0, rgb(0, 255, 0));
    TEST_ASSERT_EQUAL_HEX16(0x001F, rgb(0, 0, 255));
    TEST_ASSERT_EQUAL_HEX16(rgb(0xF0, 0xD7, 0x22), rgb24(0xF0D722));
}

// ===== text =====

static void test_glyphs_ascii_and_umlauts() {
    TEST_ASSERT_EQUAL_UINT8('A', glyphOf("A"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphAe, glyphOf("Ä"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphOe, glyphOf("Ö"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphUe, glyphOf("Ü"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphAeSmall, glyphOf("ä"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphOeSmall, glyphOf("ö"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphUeSmall, glyphOf("ü"));
    TEST_ASSERT_EQUAL_UINT8(kGlyphEszett, glyphOf("ß"));
}

static void test_glyphs_fold_other_accents() {
    TEST_ASSERT_EQUAL_UINT8('e', glyphOf("é"));
    TEST_ASSERT_EQUAL_UINT8('E', glyphOf("È"));
    TEST_ASSERT_EQUAL_UINT8('a', glyphOf("å"));
    TEST_ASSERT_EQUAL_UINT8('o', glyphOf("ø"));
    TEST_ASSERT_EQUAL_UINT8('c', glyphOf("ç"));
    TEST_ASSERT_EQUAL_UINT8('n', glyphOf("ñ"));
    TEST_ASSERT_EQUAL_UINT8('l', glyphOf("ł"));   // U+0142
    TEST_ASSERT_EQUAL_UINT8('S', glyphOf("Š"));   // U+0160
    TEST_ASSERT_EQUAL_UINT8('z', glyphOf("ž"));   // U+017E
    TEST_ASSERT_EQUAL_UINT8('-', glyphOf("–"));   // en dash, three bytes
    TEST_ASSERT_EQUAL_UINT8('\'', glyphOf("’"));
    // The folding is the one of lib/core, so what it knows beyond the two
    // Latin blocks comes along.
    TEST_ASSERT_EQUAL_UINT8('s', glyphOf("ș"));   // U+0219, Romanian
    TEST_ASSERT_EQUAL_UINT8('"', glyphOf("«"));
    TEST_ASSERT_EQUAL_UINT8('?', glyphOf("€"));
    TEST_ASSERT_EQUAL_UINT8('?', glyphOf("\xF0\x9F\x9A\x87"));  // an emoji, four bytes
}

static void test_glyphs_consume_whole_sequences() {
    const char* text = "a\xC3\xB6\xE2\x80\x93\xF0\x9F\x9A\x87z";  // a ö – (emoji) z
    TEST_ASSERT_EQUAL_INT(5, glyphCount(text));
    TEST_ASSERT_EQUAL_INT(11, glyphCount("Schönhauser"));
    TEST_ASSERT_EQUAL_INT(0, glyphCount(""));
}

// Broken UTF-8 must never make the decoder run past the terminating NUL.
static void test_glyphs_survive_malformed_utf8() {
    static const char* const kBroken[] = {
        "\xC3",              // lead byte, then the end
        "\xE2\x80",          // three-byte sequence cut short
        "\xF0\x9F\x9A",      // four-byte sequence cut short
        "\x80\x80\x80",      // continuation bytes on their own
        "\xFF\xFE",          // bytes that are never valid
        "ab\xC3",            // cut short after some text
        "\xC3" "A",          // lead byte followed by ASCII
    };
    for (const char* text : kBroken) {
        const char* p = text;
        const char* end = text + strlen(text);
        int n = 0;
        while (*p) {
            nextGlyph(p);
            TEST_ASSERT_TRUE_MESSAGE(p <= end, "decoder ran past the end");
            n++;
            TEST_ASSERT_TRUE(n <= 16);
        }
    }
    // The ASCII after a broken lead byte is not swallowed.
    const char* p = "\xC3" "A";
    TEST_ASSERT_EQUAL_UINT8('?', nextGlyph(p));
    TEST_ASSERT_EQUAL_UINT8('A', nextGlyph(p));
}

static void test_narrow_font_is_fixed_width_except_m_and_w() {
    TEST_ASSERT_EQUAL_INT(0, textWidth("", kNarrow));
    TEST_ASSERT_EQUAL_INT(4, textWidth("A", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("ABC", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("i.l", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("Äöß", kNarrow));
    // 25 characters fit across the display
    TEST_ASSERT_EQUAL_INT(124, textWidth("1234567890123456789012345", kNarrow));
    TEST_ASSERT_EQUAL_INT(7, textHeight(kNarrow));

    for (int c = '!'; c <= 'z'; c++) {
        const char text[] = {(char)c, '\0'};
        const bool wide = strchr("MWmw", c) != nullptr;
        TEST_ASSERT_EQUAL_INT_MESSAGE(wide ? 5 : 4, textWidth(text, kNarrow), text);
    }
}

// `text` as it is drawn, one string per row of LEDs.
static std::vector<std::string> picture(const char* text, TextStyle style) {
    Frame f;
    const int width = drawText(f, text, 0, 0, 0xFFFF, style);
    std::vector<std::string> rows;
    for (int y = 0; y < textHeight(style); y++) {
        std::string row;
        for (int x = 0; x < width; x++) row += f.get(x, y) != kBlack ? '#' : '.';
        rows.push_back(row);
    }
    return rows;
}

static void assertPicture(const char* text, TextStyle style, std::initializer_list<const char*> expected) {
    const std::vector<std::string> drawn = picture(text, style);
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)expected.size(), (int)drawn.size(), text);
    size_t y = 0;
    for (const char* row : expected) TEST_ASSERT_EQUAL_STRING_MESSAGE(row, drawn[y++].c_str(), text);
}

// The letters that were hard to read: "M" and "W" without their right stroke
// or with their strokes run together, "N" like an "H".
static void test_m_w_and_n_have_all_their_strokes() {
    assertPicture("M", kNarrow, {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"});
    assertPicture("W", kNarrow, {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."});
    assertPicture("N", kNarrow, {"#..#", "##.#", "##.#", "#.##", "#.##", "#..#", "#..#"});

    assertPicture("M", kWideBold, {"##....##", "###..###", "########", "##.##.##",
                                   "##....##", "##....##", "##....##"});
    assertPicture("W", kWideBold, {"##....##", "##....##", "##.##.##", "##.##.##",
                                   "##.##.##", "########", ".##..##."});
    assertPicture("m", kWideBold, {"........", "........", "#######.", "##.##.##",
                                   "##.##.##", "##.##.##", "##....##"});
    assertPicture("w", kWideBold, {"........", "........", "##....##", "##.##.##",
                                   "##.##.##", "########", ".##..##."});
    TEST_ASSERT_TRUE(picture("m", kWideBoldCaps) == picture("M", kWideBold));
    TEST_ASSERT_TRUE(picture("w", kWideBoldCaps) == picture("W", kWideBold));
}

static void test_narrow_font_draws_capitals_and_base_letters() {
    Frame lower, upper;
    drawText(lower, "schöneweide", 0, 0, 0xFFFF, kNarrow);
    drawText(upper, "SCHONEWEIDE", 0, 0, 0xFFFF, kNarrow);
    TEST_ASSERT_TRUE(litPixels(upper) > 0);
    TEST_ASSERT_TRUE(sameFrame(lower, upper));

    Frame eszett, s;
    drawText(eszett, "ß", 0, 0, 0xFFFF, kNarrow);
    drawText(s, "S", 0, 0, 0xFFFF, kNarrow);
    TEST_ASSERT_TRUE(sameFrame(eszett, s));
}

// The narrow font takes the German umlauts from a table of its own (the wide
// font has glyphs for them, so they never reach the folding in lib/core).
static void test_narrow_font_draws_every_umlaut_as_its_base_letter() {
    static const char* const kPairs[][2] = {
        {"Ä", "A"}, {"Ö", "O"}, {"Ü", "U"}, {"ä", "A"}, {"ö", "O"}, {"ü", "U"}, {"ß", "S"},
    };
    for (const auto& pair : kPairs) {
        Frame umlaut, base;
        drawText(umlaut, pair[0], 0, 0, 0xFFFF, kNarrow);
        drawText(base, pair[1], 0, 0, 0xFFFF, kNarrow);
        TEST_ASSERT_TRUE_MESSAGE(litPixels(base) > 0, pair[1]);
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(umlaut, base), pair[0]);
    }
}

static void test_wide_font_is_proportional_with_lower_case() {
    TEST_ASSERT_EQUAL_INT(5, textWidth("A", kWide));
    TEST_ASSERT_EQUAL_INT(3, textWidth("i", kWide));
    TEST_ASSERT_EQUAL_INT(3, textWidth(" ", kWide));
    TEST_ASSERT_EQUAL_INT(7, textWidth("il", kWide));  // 3 + gap + 3
    TEST_ASSERT_TRUE(textWidth("ill", kWide) < textWidth("mmm", kWide));

    Frame lower, upper;
    drawText(lower, "a", 0, 0, 0xFFFF, kWide);
    drawText(upper, "A", 0, 0, 0xFFFF, kWide);
    TEST_ASSERT_FALSE(sameFrame(lower, upper));

    Frame plain, umlaut;
    drawText(plain, "o", 0, 0, 0xFFFF, kWide);
    drawText(umlaut, "ö", 0, 0, 0xFFFF, kWide);
    TEST_ASSERT_FALSE(sameFrame(plain, umlaut));
    TEST_ASSERT_TRUE(rowLit(umlaut, 0));  // the dots
    TEST_ASSERT_FALSE(rowLit(plain, 0));
}

static void test_every_wide_glyph_is_drawn() {
    // Letters, digits and the umlauts all have ink; nothing fell out of the table.
    const char* const kInk[] = {"A", "Z", "a", "z", "0", "9", "g", "Ä", "Ö", "Ü",
                                "ä", "ö", "ü", "ß", "+", "/", "-", "'", ".", "(", ")"};
    for (const char* text : kInk) {
        Frame f;
        drawText(f, text, 0, 0, 0xFFFF, kWide);
        TEST_ASSERT_TRUE_MESSAGE(litPixels(f) > 0, text);
    }
    Frame blank;
    drawText(blank, " ", 0, 0, 0xFFFF, kWide);
    TEST_ASSERT_EQUAL_INT(0, litPixels(blank));
}

static void test_big_text_is_twice_the_size() {
    TEST_ASSERT_EQUAL_INT(14, textHeight(kBig));
    TEST_ASSERT_EQUAL_INT(2 * textWidth("U7", kWide), textWidth("U7", kBig));
    TEST_ASSERT_EQUAL_INT(2 * textWidth("M41", kWide), textWidth("M41", kBig));
    Frame f;
    drawText(f, "8", 0, 0, 0xFFFF, kBig);
    TEST_ASSERT_TRUE(rowLit(f, 0));
    TEST_ASSERT_TRUE(rowLit(f, 13));
    TEST_ASSERT_FALSE(rowLit(f, 14));
    TEST_ASSERT_EQUAL_INT(9, rightEdge(f));
}

// What drawText() reports is what it drew, for every font.
static void test_measured_width_matches_drawn_width() {
    static const char* const kTexts[] = {"U7", "M41", "S+U Rathaus Spandau", "Königs Wusterhausen",
                                         "fällt aus", "12'", "ICE 578", "W", "il1"};
    static const TextStyle kStyles[] = {kNarrow, kWide, kBig, kWideBold, kWideCaps, kWideBoldCaps};
    for (const char* text : kTexts) {
        for (TextStyle style : kStyles) {
            Frame f;
            const int width = drawText(f, text, 0, 0, 0xFFFF, style);
            TEST_ASSERT_EQUAL_INT_MESSAGE(textWidth(text, style), width, text);
            if (width <= kWidth) {
                // The ink never goes beyond the reported width.
                TEST_ASSERT_TRUE_MESSAGE(rightEdge(f) < width, text);
            }
        }
    }
}

static void test_fitted_text_that_fits_is_unchanged() {
    Frame plain, fitted;
    drawText(plain, "Ringbahn", 3, 2, 0xFFFF, kWide);
    const int width = drawTextFitted(fitted, "Ringbahn", 100, 3, 2, 0xFFFF, kWide);
    TEST_ASSERT_TRUE(sameFrame(plain, fitted));
    TEST_ASSERT_EQUAL_INT(textWidth("Ringbahn", kWide), width);
}

static void test_fitted_text_is_cut_with_a_dot() {
    // Narrow font: five glyphs are 24 LEDs wide.
    Frame cut, expected;
    const int width = drawTextFitted(cut, "ABCDEFGH", 24, 0, 0, 0xFFFF, kNarrow);
    drawText(expected, "ABCD.", 0, 0, 0xFFFF, kNarrow);
    TEST_ASSERT_TRUE(sameFrame(cut, expected));
    TEST_ASSERT_EQUAL_INT(24, width);

    // A cut never leaves a blank in front of the dot.
    Frame spaced, expectedSpaced;
    drawTextFitted(spaced, "AB CDEFGH", 19, 0, 0, 0xFFFF, kNarrow);
    drawText(expectedSpaced, "AB.", 0, 0, 0xFFFF, kNarrow);
    TEST_ASSERT_TRUE(sameFrame(spaced, expectedSpaced));
}

static void test_fitted_text_never_exceeds_its_width() {
    static const char* const kTexts[] = {"S+U Rathaus Spandau", "Sonnenallee/Baumschulenstr.",
                                         "Königs Wusterhausen", "WWWWWWWWWWWWWWWWWWWWWWWWWWWW",
                                         "   ", "ö"};
    static const TextStyle kStyles[] = {kNarrow, kWide, kBig};
    for (const char* text : kTexts) {
        for (TextStyle style : kStyles) {
            for (int maxWidth = -2; maxWidth <= 90; maxWidth++) {
                Frame f;
                const int x0 = 10;
                const int width = drawTextFitted(f, text, maxWidth, x0, 0, 0xFFFF, style);
                TEST_ASSERT_TRUE(width <= (maxWidth > 0 ? maxWidth : 0));
                TEST_ASSERT_TRUE_MESSAGE(rightEdge(f) < x0 + (maxWidth > 0 ? maxWidth : 0) ||
                                             rightEdge(f) == -1,
                                         text);
            }
        }
    }
}

static void test_split_line_between_words() {
    char first[64];
    // Wide font: "Rathaus" and "Spandau" are 41 LEDs each.
    const char* rest = splitLine("Rathaus Spandau", 50, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("Rathaus", first);
    TEST_ASSERT_EQUAL_STRING("Spandau", rest);

    rest = splitLine("Sonnenallee/Baumschulenstr.", 70, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("Sonnenallee/", first);
    TEST_ASSERT_EQUAL_STRING("Baumschulenstr.", rest);

    rest = splitLine("Hamburg-Altona", 50, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("Hamburg-", first);
    TEST_ASSERT_EQUAL_STRING("Altona", rest);

    // The last break that fits wins.
    rest = splitLine("S Königs Wusterhausen", 60, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("S Königs", first);
    TEST_ASSERT_EQUAL_STRING("Wusterhausen", rest);
}

static void test_split_line_everything_fits() {
    char first[64];
    const char* text = "Ringbahn";
    const char* rest = splitLine(text, 100, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("Ringbahn", first);
    TEST_ASSERT_EQUAL_STRING("", rest);
    TEST_ASSERT_EQUAL_PTR(text + strlen(text), rest);

    rest = splitLine("", 100, kWide, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("", first);
    TEST_ASSERT_EQUAL_STRING("", rest);
}

static void test_split_line_inside_a_long_word() {
    char first[64];
    // Narrow font: four glyphs are 19 LEDs wide.
    const char* rest = splitLine("ABCDEFGH", 19, kNarrow, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("ABCD", first);
    TEST_ASSERT_EQUAL_STRING("EFGH", rest);

    // Not even one glyph fits: still take one, so the caller makes progress.
    rest = splitLine("ABC", 1, kNarrow, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("A", first);
    TEST_ASSERT_EQUAL_STRING("BC", rest);

    // A multi-byte character is never cut in half.
    rest = splitLine("ööööö", 9, kNarrow, first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("öö", first);
    TEST_ASSERT_EQUAL_STRING("ööö", rest);
}

static void test_split_line_respects_the_buffer() {
    char small[6];
    const char* rest = splitLine("öööööööö xyz", 200, kNarrow, small, sizeof(small));
    // Everything would fit the width, but only two "ö" (four bytes) fit the buffer.
    TEST_ASSERT_EQUAL_STRING("öö", small);
    TEST_ASSERT_EQUAL_STRING("", rest);

    char none[1];
    splitLine("abc", 200, kNarrow, none, sizeof(none));
    TEST_ASSERT_EQUAL_STRING("", none);
}

// ===== style =====

static void test_style_ids_round_trip() {
    for (Style style : kAllStyles) {
        Style parsed = Style::LedMatrix;
        TEST_ASSERT_TRUE(styleFromId(styleId(style), &parsed));
        TEST_ASSERT_TRUE(parsed == style);
    }
    // The names are part of the saved settings and of the API: never change them.
    TEST_ASSERT_EQUAL_STRING("led_matrix", styleId(Style::LedMatrix));
    TEST_ASSERT_EQUAL_STRING("bvg_platform", styleId(Style::BvgPlatform));
    TEST_ASSERT_EQUAL_STRING("bvg_compact", styleId(Style::BvgCompact));
    TEST_ASSERT_EQUAL_STRING("vrr", styleId(Style::Vrr));
    TEST_ASSERT_EQUAL_STRING("bogestra", styleId(Style::Bogestra));
    TEST_ASSERT_EQUAL_STRING("schwebebahn", styleId(Style::Schwebebahn));
    TEST_ASSERT_EQUAL_STRING("kvb", styleId(Style::Kvb));
    TEST_ASSERT_EQUAL_STRING("mvg", styleId(Style::Mvg));
    TEST_ASSERT_EQUAL_STRING("hochbahn", styleId(Style::Hochbahn));
    TEST_ASSERT_EQUAL_STRING("vgf", styleId(Style::Vgf));
    TEST_ASSERT_EQUAL_STRING("db", styleId(Style::Db));
    TEST_ASSERT_EQUAL_STRING("sbahn_berlin", styleId(Style::SbahnBerlin));
    TEST_ASSERT_EQUAL_STRING("london", styleId(Style::London));
    // The numbers are not saved, but the first three are the designs every
    // device already has: the default stays the first.
    TEST_ASSERT_EQUAL_INT(0, (int)Style::LedMatrix);
    TEST_ASSERT_EQUAL_INT(kStyleCount, (int)(sizeof(kAllStyles) / sizeof(kAllStyles[0])));
}

static void test_theme_ids_round_trip() {
    for (Theme theme : kAllThemes) {
        Theme parsed = Theme::Bvg;
        TEST_ASSERT_TRUE(themeFromId(themeId(theme), &parsed));
        TEST_ASSERT_TRUE(parsed == theme);
    }
    TEST_ASSERT_EQUAL_STRING("bvg", themeId(Theme::Bvg));
    TEST_ASSERT_EQUAL_STRING("bvg_white", themeId(Theme::BvgWhite));
    TEST_ASSERT_EQUAL_STRING("amber", themeId(Theme::Amber));
    TEST_ASSERT_EQUAL_STRING("red", themeId(Theme::Red));
    TEST_ASSERT_EQUAL_STRING("green", themeId(Theme::Green));
    TEST_ASSERT_EQUAL_STRING("custom", themeId(Theme::Custom));
    TEST_ASSERT_EQUAL_INT(kThemeCount, (int)(sizeof(kAllThemes) / sizeof(kAllThemes[0])));
}

// A value from a newer or older firmware, or a damaged one, is not a design.
static void test_unknown_ids_are_rejected() {
    Style style = Style::BvgCompact;
    TEST_ASSERT_FALSE(styleFromId("split_flap", &style));
    TEST_ASSERT_FALSE(styleFromId("", &style));
    TEST_ASSERT_FALSE(styleFromId("LED_MATRIX", &style));
    TEST_ASSERT_FALSE(styleFromId(nullptr, &style));
    TEST_ASSERT_TRUE(style == Style::BvgCompact);  // untouched

    Theme theme = Theme::Amber;
    TEST_ASSERT_FALSE(themeFromId("purple", &theme));
    TEST_ASSERT_FALSE(themeFromId(nullptr, &theme));
    TEST_ASSERT_TRUE(theme == Theme::Amber);

    // Out-of-range enum values fall back to the default name instead of
    // reading outside the table.
    TEST_ASSERT_EQUAL_STRING("led_matrix", styleId((Style)200));
    TEST_ASSERT_EQUAL_STRING("bvg", themeId((Theme)200));
}

static void test_hex_colours() {
    uint32_t c = 0;
    TEST_ASSERT_TRUE(parseHexColor("#f0d722", &c));
    TEST_ASSERT_EQUAL_HEX32(0xF0D722, c);
    TEST_ASSERT_TRUE(parseHexColor("#FFA31A", &c));
    TEST_ASSERT_EQUAL_HEX32(0xFFA31A, c);

    c = 0x123456;
    static const char* const kBad[] = {"", "#", "f0d722", "#f0d72", "#f0d7222", "#g0d722",
                                       "#f0 722", " #f0d722", "#f0d722 "};
    for (const char* bad : kBad) TEST_ASSERT_FALSE_MESSAGE(parseHexColor(bad, &c), bad);
    TEST_ASSERT_FALSE(parseHexColor(nullptr, &c));
    TEST_ASSERT_EQUAL_HEX32(0x123456, c);  // untouched

    char text[8];
    formatHexColor(0xF0D722, text);
    TEST_ASSERT_EQUAL_STRING("#f0d722", text);
    formatHexColor(0x00000A, text);
    TEST_ASSERT_EQUAL_STRING("#00000a", text);
}

static void test_dark_colours_are_not_usable() {
    TEST_ASSERT_TRUE(isUsableLedColor(0xFFFFFF));
    TEST_ASSERT_TRUE(isUsableLedColor(0x0000FF));  // pure blue is dark to the eye but lit
    TEST_ASSERT_TRUE(isUsableLedColor(0x600000));
    TEST_ASSERT_FALSE(isUsableLedColor(0x000000));
    TEST_ASSERT_FALSE(isUsableLedColor(0x5F5F5F));
    TEST_ASSERT_FALSE(isUsableLedColor(0x1000000));  // not a colour at all
}

static void test_theme_colours() {
    Settings s;
    s.theme = Theme::Bvg;
    TEST_ASSERT_EQUAL_HEX32(0xF0D722, ledColor24(s));
    s.theme = Theme::BvgWhite;
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, ledColor24(s));
    s.theme = Theme::Amber;
    TEST_ASSERT_EQUAL_HEX32(0xFFA31A, ledColor24(s));
    s.theme = Theme::Custom;
    s.customColor = 0x40E0FF;
    TEST_ASSERT_EQUAL_HEX32(0x40E0FF, ledColor24(s));
    // A custom colour that would leave the display dark is not used.
    s.customColor = 0x000000;
    TEST_ASSERT_EQUAL_HEX32(kDefaultCustomColor, ledColor24(s));
    // Neither is a theme number this firmware does not know.
    s.theme = (Theme)99;
    TEST_ASSERT_EQUAL_HEX32(0xF0D722, ledColor24(s));
    // Every theme is bright enough to read.
    s.customColor = kDefaultCustomColor;
    for (Theme theme : kAllThemes) {
        s.theme = theme;
        TEST_ASSERT_TRUE(isUsableLedColor(ledColor24(s)));
    }
}

static void test_rows_per_design() {
    TEST_ASSERT_EQUAL_INT(3, rowsFor(Style::LedMatrix));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::BvgPlatform));
    TEST_ASSERT_EQUAL_INT(3, rowsFor(Style::BvgCompact));
    TEST_ASSERT_EQUAL_INT(4, rowsFor(Style::Vrr));
    TEST_ASSERT_EQUAL_INT(3, rowsFor(Style::Bogestra));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::Schwebebahn));
    TEST_ASSERT_EQUAL_INT(3, rowsFor(Style::Kvb));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::Mvg));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::Hochbahn));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::Vgf));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::Db));
    TEST_ASSERT_EQUAL_INT(2, rowsFor(Style::SbahnBerlin));
    TEST_ASSERT_EQUAL_INT(3, rowsFor(Style::London));
    // The firmware sizes its row buffer with kMaxRows.
    for (Style style : kAllStyles) {
        TEST_ASSERT_TRUE(rowsFor(style) >= 1 && rowsFor(style) <= kMaxRows);
    }
    // A design number this firmware does not know is drawn as the default.
    TEST_ASSERT_EQUAL_INT(rowsFor(Style::LedMatrix), rowsFor((Style)200));
}

// The colour theme belongs to the two one-colour BVG designs. Every other
// design has the colours of its original.
static void test_only_the_bvg_designs_use_the_theme() {
    for (Style style : kAllStyles) {
        const bool expected = style == Style::BvgPlatform || style == Style::BvgCompact;
        TEST_ASSERT_EQUAL_MESSAGE(expected, usesTheme(style), styleId(style));
    }
    TEST_ASSERT_FALSE(usesTheme((Style)200));

    const DepartureView rows[4] = {dep("U7", "Rudow", 0), dep("M41", "Sonnenallee", 12, "bus"),
                                   dep("S41", "Ringbahn", 3, "suburban"), dep("RE1", "Potsdam", 30)};
    for (Style style : kAllStyles) {
        Settings bvg = settingsFor(style, Theme::Bvg);
        Settings other = settingsFor(style, Theme::Custom);
        other.customColor = 0x40E0FF;
        Frame a, b;
        renderDepartures(a, bvg, rows, 4, clockAt(19, 3));
        renderDepartures(b, other, rows, 4, clockAt(19, 3));
        TEST_ASSERT_EQUAL_MESSAGE(usesTheme(style), !sameFrame(a, b), styleId(style));
        TEST_ASSERT_EQUAL_MESSAGE(usesTheme(style), textColor24(bvg) != textColor24(other),
                                  styleId(style));
    }
}

static void test_text_and_background_colours() {
    TEST_ASSERT_EQUAL_HEX32(0xFFCC00, textColor24(settingsFor(Style::LedMatrix)));
    TEST_ASSERT_EQUAL_HEX32(0xF0D722, textColor24(settingsFor(Style::BvgPlatform)));
    TEST_ASSERT_EQUAL_HEX32(0xFFA31A, textColor24(settingsFor(Style::BvgCompact, Theme::Amber)));
    TEST_ASSERT_EQUAL_HEX32(0xFFB000, textColor24(settingsFor(Style::Vrr)));
    TEST_ASSERT_EQUAL_HEX32(0xFFB000, textColor24(settingsFor(Style::Bogestra)));
    TEST_ASSERT_EQUAL_HEX32(0xFF8A20, textColor24(settingsFor(Style::Schwebebahn)));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColor24(settingsFor(Style::Kvb)));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColor24(settingsFor(Style::Mvg)));
    TEST_ASSERT_EQUAL_HEX32(0xFF1428, textColor24(settingsFor(Style::Hochbahn)));
    TEST_ASSERT_EQUAL_HEX32(0xF5F02D, textColor24(settingsFor(Style::Vgf)));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColor24(settingsFor(Style::Db)));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, textColor24(settingsFor(Style::SbahnBerlin)));
    TEST_ASSERT_EQUAL_HEX32(0xFF9A1E, textColor24(settingsFor(Style::London)));

    const DepartureView rows[4] = {dep("U7", "Rudow", 3), dep("U8", "Wittenau", 12),
                                   dep("U9", "Osloer Str.", 15), dep("U6", "Alt-Tegel", 20)};
    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        const bool lit = style == Style::Mvg || style == Style::Db || style == Style::SbahnBerlin;
        TEST_ASSERT_EQUAL_MESSAGE(lit, backgroundColor24(style) != 0, styleId(style));
        // Text can be read: bright enough, and on a lit background a dark one.
        TEST_ASSERT_TRUE_MESSAGE(isUsableLedColor(textColor24(s)), styleId(style));
        if (lit) {
            // A dim blue: it lights every LED of the panel.
            const uint32_t ground = backgroundColor24(style);
            const int r = (ground >> 16) & 0xFF, g = (ground >> 8) & 0xFF, b = ground & 0xFF;
            TEST_ASSERT_TRUE_MESSAGE(b <= 0x80 && g <= 0x20 && r <= 0x20, styleId(style));
        }
        // The background fills the whole panel, with and without departures.
        for (int count : {0, 1, rowsFor(style)}) {
            Frame f;
            renderDepartures(f, s, rows, count, kIdle);
            if (lit) TEST_ASSERT_EQUAL_INT_MESSAGE(kWidth * kHeight, litPixels(f), styleId(style));
            TEST_ASSERT_TRUE_MESSAGE(hasColor(f, paperOf(style)), styleId(style));
        }
    }
    TEST_ASSERT_EQUAL_HEX32(0, backgroundColor24((Style)200));
}

// ===== designs =====


static void test_line_colours() {
    TEST_ASSERT_EQUAL_HEX32(0x528DBA, lineColor24("subway", "U7"));
    TEST_ASSERT_EQUAL_HEX32(0x528DBA, lineColor24("subway", "u7"));
    TEST_ASSERT_EQUAL_HEX32(0xA23B1E, lineColor24("suburban", "S41"));
    // The three lines to the south east share their ochre.
    for (const char* line : {"S45", "S46", "S47"}) {
        TEST_ASSERT_EQUAL_HEX32(0xB4802F, lineColor24("suburban", line));
    }
    TEST_ASSERT_EQUAL_HEX32(0xBE1414, lineColor24("tram", "M10"));   // by product
    TEST_ASSERT_EQUAL_HEX32(0x9B2790, lineColor24("bus", "M41"));
    TEST_ASSERT_EQUAL_HEX32(0xFFCC00, lineColor24("spaceship", "Z9"));
    TEST_ASSERT_EQUAL_HEX32(0xFFCC00, lineColor24(nullptr, nullptr));
}

static void test_matrix_design_uses_line_colours() {
    Frame f;
    const DepartureView rows[] = {dep("U7", "Rudow", 125)};
    renderDepartures(f, settingsFor(Style::LedMatrix), rows, 1, kIdle);
    TEST_ASSERT_EQUAL_HEX16(rgb24(0x528DBA), f.get(0, 1));     // badge
    TEST_ASSERT_TRUE(hasColor(f, rgb(255, 255, 255)));          // destination and badge text
    TEST_ASSERT_TRUE(hasColor(f, rgb(255, 204, 0)));            // the time, "2h"
    TEST_ASSERT_EQUAL_INT(kWidth - 2, rightEdge(f));            // which ends one LED before the edge
}

static void test_matrix_design_picks_readable_badge_text() {
    // Dark text on the yellow U4, white text on the dark blue U8.
    Frame u4, u8;
    const DepartureView yellow[] = {dep("U4", "", 5)};
    const DepartureView blue[] = {dep("U8", "", 5)};
    renderDepartures(u4, settingsFor(Style::LedMatrix), yellow, 1, kIdle);
    renderDepartures(u8, settingsFor(Style::LedMatrix), blue, 1, kIdle);
    const int badgeWidth = textWidth("U4", kNarrow) + 3;
    bool darkOnYellow = false, whiteOnYellow = false, whiteOnBlue = false;
    for (int y = 1; y < 10; y++) {
        for (int x = 0; x < badgeWidth; x++) {
            if (u4.get(x, y) == kBlack) darkOnYellow = true;
            if (u4.get(x, y) == rgb(255, 255, 255)) whiteOnYellow = true;
            if (u8.get(x, y) == rgb(255, 255, 255)) whiteOnBlue = true;
        }
    }
    TEST_ASSERT_TRUE(darkOnYellow);
    TEST_ASSERT_FALSE(whiteOnYellow);
    TEST_ASSERT_TRUE(whiteOnBlue);
}

static void test_matrix_design_time_states() {
    const Settings s = settingsFor(Style::LedMatrix);
    Frame now, late, cancelled, unknown, hours;

    const DepartureView arriving[] = {dep("U7", "Rudow", 0)};
    renderDepartures(now, s, arriving, 1, kIdle);
    TEST_ASSERT_TRUE(hasColor(now, rgb(0, 255, 0)));

    DepartureView delayed = dep("U7", "Rudow", 4);
    delayed.delaySeconds = 300;
    renderDepartures(late, s, &delayed, 1, kIdle);
    TEST_ASSERT_TRUE(hasColor(late, rgb(255, 0, 0)));
    TEST_ASSERT_FALSE(hasColor(late, rgb(255, 204, 0)));

    DepartureView gone = dep("U7", "Rudow", 4);
    gone.cancelled = true;
    renderDepartures(cancelled, s, &gone, 1, kIdle);
    TEST_ASSERT_TRUE(hasColor(cancelled, rgb(255, 0, 0)));
    TEST_ASSERT_TRUE(hasColor(cancelled, rgb(100, 100, 100)));  // destination greyed out

    // An unknown time is "--", not "jetzt".
    const DepartureView noTime[] = {dep("U7", "Rudow", -1)};
    renderDepartures(unknown, s, noTime, 1, kIdle);
    TEST_ASSERT_FALSE(hasColor(unknown, rgb(0, 255, 0)));
    TEST_ASSERT_TRUE(hasColor(unknown, rgb(255, 204, 0)));

    const DepartureView farAway[] = {dep("U7", "Rudow", 125)};
    renderDepartures(hours, s, farAway, 1, kIdle);
    TEST_ASSERT_TRUE(hasColor(hours, rgb(255, 204, 0)));
}

// The one-colour designs light nothing but their LED colour, whatever state
// a departure is in.
static void test_one_colour_designs_use_one_colour() {
    DepartureView rows[3] = {dep("U7", "S+U Rathaus Spandau", 0), dep("M41", "Sonnenallee", 12, "bus"),
                             dep("RE1", "Frankfurt (Oder)", 30, "regional")};
    rows[1].delaySeconds = 600;
    rows[2].cancelled = true;
    const FrameState stale = {0, true};

    for (Style style : {Style::BvgPlatform, Style::BvgCompact}) {
        for (Theme theme : kAllThemes) {
            Settings s = settingsFor(style, theme);
            s.customColor = 0x40E0FF;
            const Color led = rgb24(ledColor24(s));
            Frame f;
            renderDepartures(f, s, rows, 3, stale);
            TEST_ASSERT_TRUE(litPixels(f) > 100);
            for (int y = 0; y < kHeight; y++) {
                for (int x = 0; x < kWidth; x++) {
                    const Color c = f.get(x, y);
                    TEST_ASSERT_TRUE_MESSAGE(c == kBlack || c == led, styleId(style));
                }
            }
        }
    }
}

static void test_designs_show_their_number_of_rows() {
    const DepartureView rows[5] = {dep("U1", "A", 1), dep("U2", "B", 2), dep("U3", "C", 3),
                                   dep("U4", "D", 4), dep("U5", "E", 5)};
    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        Frame all, exact, none, null;
        renderDepartures(all, s, rows, 5, kIdle);
        renderDepartures(exact, s, rows, rowsFor(style), kIdle);
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(all, exact), styleId(style));  // surplus ignored

        // Nothing to show: no departure is drawn. What is left is dark, or
        // what the design shows around its departures (a headline, a clock).
        renderDepartures(none, s, rows, 0, kIdle);
        renderDepartures(null, s, nullptr, 3, kIdle);
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(none, null), styleId(style));
        TEST_ASSERT_TRUE_MESSAGE(inkPixels(none, style) < inkPixels(exact, style), styleId(style));

        // One row fewer changes the picture: the last row really is drawn.
        Frame fewer;
        renderDepartures(fewer, s, rows, rowsFor(style) - 1, kIdle);
        TEST_ASSERT_FALSE_MESSAGE(sameFrame(fewer, exact), styleId(style));
    }
    for (Style style : kClassicStyles) {
        const Settings s = settingsFor(style);
        Frame exact, fewer, none;
        renderDepartures(exact, s, rows, rowsFor(style), kIdle);
        renderDepartures(fewer, s, rows, rowsFor(style) - 1, kIdle);
        renderDepartures(none, s, rows, 0, kIdle);
        TEST_ASSERT_TRUE(litPixels(fewer) < litPixels(exact));
        TEST_ASSERT_EQUAL_INT(0, litPixels(none));
    }
}

static void test_rendering_starts_from_a_clean_frame() {
    for (Style style : kAllStyles) {
        Frame dirty, clean;
        dirty.fillRect(0, 0, kWidth, kHeight, 0xFFFF);
        const DepartureView rows[] = {dep("U7", "Rudow", 5)};
        renderDepartures(dirty, settingsFor(style), rows, 1, kIdle);
        renderDepartures(clean, settingsFor(style), rows, 1, kIdle);
        TEST_ASSERT_TRUE(sameFrame(dirty, clean));
    }
}

// Whatever the destination and however long the line name: the destination
// keeps its dark columns to the line on its left and to the time on its
// right (two in the matrix design, three in the one-colour designs), and
// changes neither of them.
static void test_destination_never_runs_into_line_or_time() {
    static const char* const kDirections[] = {
        "S+U Rathaus Spandau",
        "Sonnenallee/Baumschulenstr.",
        "S Königs Wusterhausen über Flughafen BER Terminal 1-2",
        "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
        "Schöneweide/Sterndamm-Südöstliche Überlandstraße",
        "A B C D E F G H I J K L M N O P Q R S T U V W X Y Z",
        "                                        x",
    };
    static const char* const kLines[] = {"U7", "M41", "RE66", "ICE 1578",
                                         "Schnellbus X11 Express über Flughafen"};
    static const int kMinutes[] = {-1, 0, 7, 28, 125, 1000};

    // Besides the fixed texts one destination of every width, so that every
    // line and time meets one that just fits on a single line and one that
    // just does not.
    std::vector<std::string> directions(std::begin(kDirections), std::end(kDirections));
    for (const std::string& text : destinationsOfEveryWidth()) directions.push_back(text);

    for (Style style : kClassicStyles) {
        const Settings s = settingsFor(style);
        for (const char* line : kLines) {
            for (int minutes : kMinutes) {
                for (int cancelled = 0; cancelled < 2; cancelled++) {
                    DepartureView d = dep(line, "", minutes);
                    d.cancelled = cancelled != 0;

                    // Without a destination: the line and the time alone.
                    Frame bare;
                    renderDepartures(bare, s, &d, 1, kIdle);

                    for (const std::string& text : directions) {
                        const char* direction = text.c_str();
                        d.direction = direction;
                        Frame f;
                        renderDepartures(f, s, &d, 1, kIdle);
                        const std::string what =
                            std::string(styleId(style)) + " / " + line + " / " + direction;

                        // Everything the destination added, and nothing else changed.
                        int first = kWidth, last = -1;
                        for (int y = 0; y < kHeight; y++) {
                            for (int x = 0; x < kWidth; x++) {
                                if (bare.get(x, y) != kBlack) {
                                    TEST_ASSERT_EQUAL_HEX16_MESSAGE(bare.get(x, y), f.get(x, y),
                                                                    what.c_str());
                                } else if (f.get(x, y) != kBlack) {
                                    if (x < first) first = x;
                                    if (x > last) last = x;
                                }
                            }
                        }
                        if (last < 0) continue;  // no room for any of it
                        // The dark columns each design keeps on both sides.
                        const int gap = style == Style::LedMatrix ? 2 : 3;
                        for (int x = first - gap; x <= last + gap; x++) {
                            TEST_ASSERT_FALSE_MESSAGE(columnLit(bare, x), what.c_str());
                        }
                    }
                }
            }
        }
    }
}

// A line name of any length leaves the time where it is and room for a
// destination.
// The data sources hand over labels of up to nine characters and never cut a
// train's number. Every design draws such a label whole: "TGV 9876." would be
// another train.
static void test_nine_character_line_names_are_drawn_whole() {
    static const char* const kLabels[] = {"WWWWWWWWW", "TGV 98765", "ICE 10056", "RE 123456"};
    for (Style style : kClassicStyles) {
        const Settings s = settingsFor(style);
        const TextStyle font = style == Style::LedMatrix ? kNarrow : kWide;
        // The matrix design draws the name one column into its badge.
        const int x0 = style == Style::LedMatrix ? 1 : 0;
        for (const char* label : kLabels) {
            const DepartureView row[] = {dep(label, "", 5)};
            Frame f;
            renderDepartures(f, s, row, 1, kIdle);

            // The same text drawn on its own, at the place and in the colour
            // the design used: the first glyph of every label has ink in its
            // top left corner or right below it.
            const int width = textWidth(label, font);
            auto litInLabelColumns = [&](int y) {
                for (int x = 0; x < x0 + width; x++)
                    if (f.get(x, y) != kBlack) return true;
                return false;
            };
            int y0 = 0;
            while (y0 < kHeight && !litInLabelColumns(y0)) y0++;
            if (style == Style::LedMatrix) y0++;  // the badge starts a row above the text
            TEST_ASSERT_TRUE_MESSAGE(y0 + textHeight(font) <= kHeight, label);
            Color ink = kBlack;
            const Color paper = style == Style::LedMatrix ? f.get(0, y0) : kBlack;
            for (int y = y0; y < y0 + textHeight(font) && ink == kBlack; y++)
                for (int x = x0; x < x0 + width && ink == kBlack; x++)
                    if (f.get(x, y) != paper) ink = f.get(x, y);
            TEST_ASSERT_TRUE_MESSAGE(ink != kBlack || paper != kBlack, label);

            Frame alone;
            drawText(alone, label, x0, y0, 0xFFFF, font);
            for (int y = y0; y < y0 + textHeight(font); y++) {
                for (int x = x0; x < x0 + width; x++) {
                    const bool expected = alone.get(x, y) != kBlack;
                    const bool drawn = f.get(x, y) == ink && ink != paper;
                    TEST_ASSERT_EQUAL_MESSAGE(expected, drawn, label);
                }
            }
        }
    }
}

static void test_long_line_names_are_cut() {
    for (Style style : kClassicStyles) {
        const Settings s = settingsFor(style);
        const DepartureView shortLine[] = {dep("U7", "", 5)};
        const DepartureView longLine[] = {dep("Schnellbus X11 Express über Flughafen", "", 5)};
        const DepartureView longLineTo[] = {dep("Schnellbus X11 Express über Flughafen", "Rudow", 5)};
        Frame a, b, c;
        renderDepartures(a, s, shortLine, 1, kIdle);
        renderDepartures(b, s, longLine, 1, kIdle);
        renderDepartures(c, s, longLineTo, 1, kIdle);
        // The time (right fifth of the display) is the same for both lines.
        for (int y = 0; y < kHeight; y++) {
            for (int x = kWidth - 26; x < kWidth; x++) {
                TEST_ASSERT_EQUAL_HEX16_MESSAGE(a.get(x, y), b.get(x, y), styleId(style));
            }
        }
        // The long name is wider than the short one, but ends before the
        // middle of the display.
        auto lineEnd = [](const Frame& f) {
            int x = kWidth - 27;
            while (x >= 0 && !columnLit(f, x)) x--;
            return x;
        };
        TEST_ASSERT_TRUE_MESSAGE(lineEnd(b) > lineEnd(a), styleId(style));
        TEST_ASSERT_TRUE_MESSAGE(lineEnd(b) < kWidth / 2, styleId(style));
        TEST_ASSERT_TRUE_MESSAGE(litPixels(c) > litPixels(b), "destination is still drawn");
    }
}

static void test_platform_design_layout() {
    const Settings s = settingsFor(Style::BvgPlatform);
    const DepartureView rows[2] = {dep("U7", "Rudow", 3), dep("U8", "Wittenau", 12)};
    Frame f;
    renderDepartures(f, s, rows, 2, kIdle);
    // Two rows of big text with a dark band between them.
    TEST_ASSERT_TRUE(rowLit(f, 0));
    TEST_ASSERT_TRUE(rowLit(f, 13));
    for (int y = 14; y < 18; y++) TEST_ASSERT_FALSE(rowLit(f, y));
    TEST_ASSERT_TRUE(rowLit(f, 18));
    TEST_ASSERT_TRUE(rowLit(f, 31));
    TEST_ASSERT_EQUAL_INT(0, leftEdge(f));
    TEST_ASSERT_EQUAL_INT(kWidth - 1, rightEdge(f));  // the minute tick
}

static void test_platform_design_wraps_long_destinations() {
    const Settings s = settingsFor(Style::BvgPlatform);
    Frame oneLine, twoLines;
    const DepartureView shortRow[] = {dep("U7", "Rudow", 3)};
    const DepartureView longRow[] = {dep("U7", "Sonnenallee/Baumschulenstr.", 3)};
    renderDepartures(oneLine, s, shortRow, 1, kIdle);
    renderDepartures(twoLines, s, longRow, 1, kIdle);
    // In the destination column a single line sits in the middle of the row,
    // two lines use its full height.
    auto destRowLit = [](const Frame& f, int y) {
        for (int x = 37; x < 100; x++)
            if (f.get(x, y) != kBlack) return true;
        return false;
    };
    TEST_ASSERT_FALSE(destRowLit(oneLine, 0));
    TEST_ASSERT_TRUE(destRowLit(oneLine, 5));
    TEST_ASSERT_FALSE(destRowLit(oneLine, 12));
    TEST_ASSERT_TRUE(destRowLit(twoLines, 0));
    TEST_ASSERT_TRUE(destRowLit(twoLines, 12));
}

// "S+U " is dropped only when the destination would not fit with it.
static void test_station_mark_is_dropped_only_when_needed() {
    const Settings s = settingsFor(Style::BvgCompact);
    Frame with, without, kept, plain;

    const DepartureView longWith[] = {dep("U7", "S+U Rathaus Spandau", 0)};
    const DepartureView longWithout[] = {dep("U7", "Rathaus Spandau", 0)};
    renderDepartures(with, s, longWith, 1, kIdle);
    renderDepartures(without, s, longWithout, 1, kIdle);
    TEST_ASSERT_TRUE(sameFrame(with, without));

    const DepartureView shortWith[] = {dep("U8", "S+U Wittenau", 7)};
    const DepartureView shortWithout[] = {dep("U8", "Wittenau", 7)};
    renderDepartures(kept, s, shortWith, 1, kIdle);
    renderDepartures(plain, s, shortWithout, 1, kIdle);
    TEST_ASSERT_FALSE(sameFrame(kept, plain));

    // A destination that consists of nothing but the mark is left alone.
    Frame markOnly, empty;
    const DepartureView onlyMark[] = {dep("U8", "S+U ", 7)};
    const DepartureView noDest[] = {dep("U8", "", 7)};
    renderDepartures(markOnly, s, onlyMark, 1, kIdle);
    renderDepartures(empty, s, noDest, 1, kIdle);
    TEST_ASSERT_FALSE(sameFrame(markOnly, empty));
}

static void test_arriving_row_blinks_when_enabled() {
    const DepartureView rows[2] = {dep("U7", "Rudow", 0), dep("U8", "Wittenau", 7)};
    const FrameState on = {0, false}, off = {500, false}, onAgain = {1000, false};

    for (Style style : kAllStyles) {
        Settings s = settingsFor(style);
        Frame steadyOn, steadyOff;
        renderDepartures(steadyOn, s, rows, 2, on);
        renderDepartures(steadyOff, s, rows, 2, off);
        darkenClockColon(steadyOn, style);
        darkenClockColon(steadyOff, style);
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(steadyOn, steadyOff), "no blinking unless enabled");

        s.blinkArriving = true;
        Frame blinkOn, blinkOff, blinkOnAgain;
        renderDepartures(blinkOn, s, rows, 2, on);
        renderDepartures(blinkOff, s, rows, 2, off);
        renderDepartures(blinkOnAgain, s, rows, 2, onAgain);
        darkenClockColon(blinkOn, style);
        darkenClockColon(blinkOff, style);
        darkenClockColon(blinkOnAgain, style);
        TEST_ASSERT_TRUE(sameFrame(blinkOn, steadyOn));
        TEST_ASSERT_TRUE(sameFrame(blinkOnAgain, steadyOn));
        if (style == Style::Kvb) {
            // Köln: the row's blue stripe stays while the row itself is dark.
            const Color stripe = rgb24(0x0C1A50);
            for (int y = 0; y < kHeight; y++) {
                for (int x = 0; x < kWidth; x++) {
                    if (y < 10) TEST_ASSERT_EQUAL_HEX16(stripe, blinkOff.get(x, y));
                    else TEST_ASSERT_EQUAL_HEX16(blinkOn.get(x, y), blinkOff.get(x, y));
                }
            }
            TEST_ASSERT_FALSE(sameFrame(blinkOn, blinkOff));
            continue;
        }
        TEST_ASSERT_TRUE_MESSAGE(inkPixels(blinkOff, style) < inkPixels(blinkOn, style),
                                 styleId(style));
        TEST_ASSERT_TRUE(inkPixels(blinkOff, style) > 0);  // the other row stays

        // Dark phase: only the first row is missing, or the words that say
        // it is leaving. Its place stays empty, the second row does not move
        // up.
        const Color paper = paperOf(style);
        for (int y = 0; y < kHeight; y++) {
            for (int x = 0; x < kWidth; x++) {
                if (blinkOff.get(x, y) != paper) {
                    TEST_ASSERT_EQUAL_HEX16_MESSAGE(blinkOn.get(x, y), blinkOff.get(x, y),
                                                    styleId(style));
                }
            }
        }
    }
}

static void test_cancelled_and_unknown_rows_do_not_blink() {
    for (Style style : kAllStyles) {
        Settings s = settingsFor(style);
        s.blinkArriving = true;
        DepartureView cancelled = dep("U7", "Rudow", 0);
        cancelled.cancelled = true;
        const DepartureView unknown = dep("U7", "Rudow", -1);
        const FrameState on = {0, false}, off = {500, false};
        for (const DepartureView& d : {cancelled, unknown}) {
            Frame a, b;
            renderDepartures(a, s, &d, 1, on);
            renderDepartures(b, s, &d, 1, off);
            darkenClockColon(a, style);
            darkenClockColon(b, style);
            TEST_ASSERT_TRUE_MESSAGE(sameFrame(a, b), styleId(style));
        }
    }
}

static void test_stale_mark_blinks_in_the_corner() {
    // The last row once as an ordinary departure and once cancelled: the
    // "fällt aus" of the platform design ends closest to the corner.
    for (int cancelledLast = 0; cancelledLast < 2; cancelledLast++) {
        for (Style style : kAllStyles) {
            DepartureView rows[kMaxRows] = {dep("U7", "Rudow", 3), dep("U8", "Wittenau", 12),
                                            dep("U9", "Osloer Str.", 15),
                                            dep("U6", "Alt-Mariendorf", 21)};
            rows[rowsFor(style) - 1].cancelled = cancelledLast != 0;
            const Settings s = settingsFor(style);
            Frame fresh, staleOn, freshLater, staleOff;
            renderDepartures(fresh, s, rows, kMaxRows, FrameState{0, false});
            renderDepartures(staleOn, s, rows, kMaxRows, FrameState{0, true});
            renderDepartures(freshLater, s, rows, kMaxRows, FrameState{500, false});
            renderDepartures(staleOff, s, rows, kMaxRows, FrameState{500, true});
            TEST_ASSERT_TRUE_MESSAGE(sameFrame(freshLater, staleOff), styleId(style));
            TEST_ASSERT_FALSE(sameFrame(fresh, staleOn));
            // The mark sits where no design draws anything else, with an
            // empty column between it and the nearest text...
            const Color paper = paperOf(style);
            for (int y = kHeight - 2; y < kHeight; y++) {
                for (int x = kWidth - 3; x < kWidth; x++) {
                    TEST_ASSERT_EQUAL_HEX16_MESSAGE(paper, fresh.get(x, y), styleId(style));
                }
                for (int x = kWidth - 2; x < kWidth; x++) {
                    TEST_ASSERT_TRUE(staleOn.get(x, y) != paper);
                }
            }
            // ...and is the only difference.
            TEST_ASSERT_EQUAL_INT_MESSAGE(4, differingPixels(fresh, staleOn), styleId(style));
            // Red on the colourful design, otherwise in the design's own
            // colour, so that a one-colour display stays one.
            const Color expected =
                style == Style::LedMatrix ? rgb(255, 0, 0) : rgb24(textColor24(s));
            TEST_ASSERT_EQUAL_HEX16(expected, staleOn.get(kWidth - 1, kHeight - 1));
        }
    }
}

// A steady picture, for when the panel is not redrawn for a while: whatever
// blinks is lit, at any time.
static void test_steady_frame_shows_everything_that_blinks() {
    const DepartureView rows[2] = {dep("U7", "Rudow", 0), dep("U8", "Wittenau", 7)};
    for (Style style : kAllStyles) {
        Settings s = settingsFor(style);
        s.blinkArriving = true;
        FrameState lit, dark, held;
        lit.nowMs = 0;
        lit.stale = true;
        dark.nowMs = 500;
        dark.stale = true;
        held.nowMs = 500;
        held.stale = true;
        held.steady = true;
        Frame a, b, c;
        renderDepartures(a, s, rows, 2, lit);
        renderDepartures(b, s, rows, 2, dark);
        renderDepartures(c, s, rows, 2, held);
        TEST_ASSERT_FALSE(sameFrame(a, b));
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(a, c), styleId(style));
    }
}

// A missing string is drawn as an empty one.
static void test_null_strings_are_empty_strings() {
    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        DepartureView nothing = dep(nullptr, nullptr, 5, nullptr);
        DepartureView empty = dep("", "", 5, "");
        Frame a, b;
        renderDepartures(a, s, &nothing, 1, kIdle);
        renderDepartures(b, s, &empty, 1, kIdle);
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(a, b), styleId(style));
        TEST_ASSERT_TRUE(litPixels(a) > 0);  // the time
    }
}

// Line names and destinations come from the network: nothing in them may
// make a design write outside the frame or hang.
static void test_designs_survive_hostile_input() {
    const std::string huge(600, 'W');
    static const char* const kNasty[] = {"", " ", "\xC3", "\xF0\x9F\x9A\x87\xF0\x9F\x9A\x87",
                                         "\x80\x80\x80\x80", "a\tb\nc", "-----/////-----"};
    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        for (const char* a : kNasty) {
            for (const char* b : kNasty) {
                const DepartureView rows[kMaxRows] = {dep(a, b, 0), dep(b, a, 5),
                                                      dep(a, huge.c_str(), 150), dep(b, b, -1)};
                Frame f;
                renderDepartures(f, s, rows, kMaxRows, FrameState{0, true});
                TEST_ASSERT_TRUE(inkPixels(f, style) < kWidth * kHeight);
            }
        }
        DepartureView big[kMaxRows] = {dep(huge.c_str(), huge.c_str(), 1),
                                       dep(huge.c_str(), "", 22), dep("", huge.c_str(), 333),
                                       dep(huge.c_str(), huge.c_str(), 2000000000)};
        Frame f;
        renderDepartures(f, s, big, kMaxRows, kIdle);
        TEST_ASSERT_TRUE(litPixels(f) > 0);

        // Numbers no clock or calendar has, and counts no design shows.
        for (DepartureView& d : big) {
            d.hasTime = true;
            d.hour = 250;
            d.minute = 199;
            d.delaySeconds = -2000000000;
        }
        big[1].delaySeconds = 2000000000;
        big[2].minutes = -2000000000;
        FrameState odd;
        odd.clock.valid = true;
        odd.clock.hour = 255;
        odd.clock.minute = 255;
        odd.clock.weekday = 255;
        odd.clock.day = 255;
        odd.clock.month = 255;
        odd.clock.year = 65535;
        renderDepartures(f, s, big, kMaxRows, odd);
        TEST_ASSERT_TRUE(inkPixels(f, style) < kWidth * kHeight);
        TEST_ASSERT_TRUE(litPixels(f) > 0);
        // More rows than the design has: the surplus is ignored. Fewer than
        // none: the same picture as with none.
        Frame surplus, negative, none;
        renderDepartures(surplus, s, big, 100, odd);
        TEST_ASSERT_TRUE(sameFrame(f, surplus));
        renderDepartures(negative, s, big, -5, odd);
        renderDepartures(none, s, big, 0, odd);
        TEST_ASSERT_TRUE(sameFrame(none, negative));
        TEST_ASSERT_TRUE(inkPixels(negative, style) < inkPixels(f, style));
    }
}

// The MatrixPortal S3 build shows a colour in 32 steps per channel and dims
// the panel by handing the driver darker colours (lib/core/src/
// core_dimming.h). A design has to survive that: two colours that meet in
// the picture must still be two colours on the panel, or a text melts into
// what is behind it.
struct DimmedEdges {
    int edges = 0;         // places where two different colours meet in the frame
    int lost = 0;          // of those: one colour on the panel
    int lostAtBlackOrWhite = 0;  // of those: with black or white on one side
};
static DimmedEdges dimmedEdges(const Frame& f, int brightness) {
    core::Dimming table;
    core::dimmingTable((uint8_t)brightness, table);
    DimmedEdges result;
    for (int y = 0; y < kHeight; y++) {
        for (int x = 0; x < kWidth; x++) {
            for (int direction = 0; direction < 2; direction++) {
                const int x2 = x + (direction == 0 ? 1 : 0);
                const int y2 = y + (direction == 1 ? 1 : 0);
                if (x2 >= kWidth || y2 >= kHeight) continue;
                const Color a = f.get(x, y);
                const Color b = f.get(x2, y2);
                if (a == b) continue;
                result.edges++;
                if (core::dimColor(a, table) != core::dimColor(b, table)) continue;
                result.lost++;
                if (a == 0x0000 || b == 0x0000 || a == 0xFFFF || b == 0xFFFF) result.lostAtBlackOrWhite++;
            }
        }
    }
    return result;
}

static void test_designs_stay_readable_on_a_panel_of_32_steps() {
    DepartureView scenes[4][4] = {
        {depAt("S7", "Ahrensfelde", 3, 12, 37, "suburban"), depAt("U7", "Rudow", 8, 12, 42),
         depAt("M41", "Sonnenallee", 0, 12, 34, "bus"), depAt("S3", "Erkner", 15, 12, 49, "suburban")},
        {depAt("U2", "Pankow", 0, 12, 34), depAt("S5", "Strausberg Nord", 4, 12, 38, "suburban"),
         depAt("U8", "Wittenau", 7, 12, 41), depAt("RE1", "Frankfurt (Oder)", 22, 12, 56, "regional")},
        {depAt("M10", "Warschauer Str.", 1, 12, 35, "tram"), depAt("U1", "Uhlandstr.", 2, 12, 36),
         depAt("S41", "Ring", 6, 12, 40, "suburban"), depAt("100", "Zoo", 11, 12, 45, "bus")},
        // The lines whose colours are nearest to the blue backgrounds, the
        // worst of them in the two rows that every design draws.
        {depAt("U8", "Wittenau", 7, 12, 41), depAt("U6", "Alt-Mariendorf", 2, 12, 36),
         depAt("S3", "Erkner", 15, 12, 49, "suburban"), depAt("U9", "Osloer Str.", 9, 12, 43)},
    };
    scenes[0][1].delaySeconds = 120;
    scenes[1][1].delaySeconds = 300;
    scenes[1][2].cancelled = true;
    for (auto& rows : scenes) {
        for (int i = 0; i < 4; i++) rows[i].position = (uint8_t)(i + 1);
    }

    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        for (const auto& rows : scenes) {
            Frame f;
            renderDepartures(f, s, rows, 4, clockAt(12, 34));
            // From a dim room to full brightness. 80 is the brightness a new
            // device starts with, 230 the most there is.
            //  - Nothing melts into white or into black, so no text is lost.
            //  - Two dark colours can become one where the panel has few
            //    steps left: in mvg and sbahn_berlin the box of a blue line
            //    takes the colour of the blue around it, the U8 up to a
            //    brightness of 62. From 63 on, and in every other design
            //    from 30 on, no two colours that meet become one.
            const bool boxOnBlue = style == Style::Mvg || style == Style::SbahnBerlin;
            for (int brightness : {30, 50, 62, 63, 80, 120, 180, 230}) {
                const DimmedEdges dimmed = dimmedEdges(f, brightness);
                TEST_ASSERT_TRUE_MESSAGE(dimmed.edges > 500, styleId(style));  // the picture is not empty
                TEST_ASSERT_EQUAL_INT_MESSAGE(0, dimmed.lostAtBlackOrWhite, styleId(style));
                if (!boxOnBlue || brightness >= 63) TEST_ASSERT_EQUAL_INT_MESSAGE(0, dimmed.lost, styleId(style));
            }
            // At the lowest brightness that can be asked for, a channel has
            // three steps left, and more boxes go that way. Still nothing
            // melts into white or into black, and the picture as a whole
            // holds: in these scenes at most a tenth of the edges are lost.
            const DimmedEdges darkest = dimmedEdges(f, 1);
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, darkest.lostAtBlackOrWhite, styleId(style));
            TEST_ASSERT_TRUE_MESSAGE(darkest.lost * 10 <= darkest.edges, styleId(style));
        }
    }

    // The designs with a lit background keep its colour: the blue stays
    // blue, at every brightness. (Its small parts of red and green must not
    // be lit as strongly as the blue, which would make it grey.)
    for (Style style : {Style::Mvg, Style::Db, Style::SbahnBerlin}) {
        Frame f;
        renderDepartures(f, settingsFor(style), scenes[0], 4, clockAt(12, 34));
        const Color ground = f.get(kWidth - 1, kHeight - 1);
        int filled = 0;
        for (int y = 0; y < kHeight; y++)
            for (int x = 0; x < kWidth; x++)
                if (f.get(x, y) == ground) filled++;
        TEST_ASSERT_TRUE_MESSAGE(filled > kWidth * kHeight / 2, styleId(style));  // it is the background
        for (int brightness : {1, 30, 80, 230}) {
            core::Dimming table;
            core::dimmingTable((uint8_t)brightness, table);
            const uint16_t shown = core::dimColor(ground, table);
            TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, shown & 0xFFE0, styleId(style));  // no red, no green
            TEST_ASSERT_TRUE_MESSAGE((shown & 0x001F) >= 1, styleId(style));
        }
    }
}

static void test_message_is_centred() {
    Frame f;
    const char* one[] = {"Warte auf Daten..."};
    drawMessage(f, one, 1, 0xFFFF);
    const int width = textWidth(one[0], kNarrow);
    TEST_ASSERT_EQUAL_INT((kWidth - width) / 2, leftEdge(f));
    // One line of 7 LEDs in the middle of 32.
    int top = 0;
    while (!rowLit(f, top)) top++;
    int bottom = kHeight - 1;
    while (!rowLit(f, bottom)) bottom--;
    TEST_ASSERT_EQUAL_INT(7, bottom - top + 1);
    TEST_ASSERT_TRUE((top - (kHeight - 1 - bottom)) >= -1 && (top - (kHeight - 1 - bottom)) <= 1);
}

static void test_message_takes_up_to_three_lines() {
    const char* lines[] = {"Keine Daten", "Quelle nicht erreichbar", "abfahrtsmonitor.local",
                           "this line is ignored"};
    Frame three, four;
    drawMessage(three, lines, 3, 0xFFFF);
    drawMessage(four, lines, 4, 0xFFFF);
    TEST_ASSERT_TRUE(sameFrame(three, four));
    // Three lines of 7 LEDs with 3 between them: rows 2..28.
    TEST_ASSERT_FALSE(rowLit(three, 1));
    TEST_ASSERT_TRUE(rowLit(three, 2));
    TEST_ASSERT_TRUE(rowLit(three, 28));
    TEST_ASSERT_FALSE(rowLit(three, 29));

    Frame two;
    drawMessage(two, lines, 2, 0xFFFF);
    TEST_ASSERT_TRUE(litPixels(two) < litPixels(three));
}

static void test_message_fits_25_characters_and_cuts_longer_lines() {
    const char* fits[] = {"1234567890123456789012345"};
    Frame f;
    drawMessage(f, fits, 1, 0xFFFF);
    TEST_ASSERT_TRUE(leftEdge(f) >= 1);
    TEST_ASSERT_TRUE(rightEdge(f) <= kWidth - 2);

    const char* tooLong[] = {"12345678901234567890123456789012345"};
    Frame cut;
    drawMessage(cut, tooLong, 1, 0xFFFF);
    TEST_ASSERT_TRUE(leftEdge(cut) >= 0);
    TEST_ASSERT_TRUE(rightEdge(cut) <= kWidth - 1);
}

static void test_message_handles_nothing_to_show() {
    Frame f;
    f.fillRect(0, 0, kWidth, kHeight, 0xFFFF);
    drawMessage(f, nullptr, 2, 0xFFFF);
    TEST_ASSERT_EQUAL_INT(0, litPixels(f));  // still clears the frame

    const char* withNull[] = {nullptr, "ok"};
    drawMessage(f, withNull, 2, 0xFFFF);
    TEST_ASSERT_TRUE(litPixels(f) > 0);

    drawMessage(f, withNull, 0, 0xFFFF);
    TEST_ASSERT_EQUAL_INT(0, litPixels(f));
}

static void test_message_colour_follows_the_design() {
    TEST_ASSERT_EQUAL_HEX16(rgb(255, 204, 0), messageColor(settingsFor(Style::LedMatrix)));
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFFA31A),
                            messageColor(settingsFor(Style::BvgPlatform, Theme::Amber)));
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFFFFFF),
                            messageColor(settingsFor(Style::BvgCompact, Theme::BvgWhite)));
    // The other networks' designs: their own colour, whatever the theme. A
    // status text stands on a dark panel, also where departures have a
    // background.
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFFB000), messageColor(settingsFor(Style::Vrr, Theme::Green)));
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFF1428), messageColor(settingsFor(Style::Hochbahn)));
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFFFFFF), messageColor(settingsFor(Style::Mvg, Theme::Red)));
    for (Style style : kAllStyles) {
        const Settings s = settingsFor(style);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(rgb24(textColor24(s)), messageColor(s), styleId(style));
    }
}

// ===== text styles of the network designs =====

// Bold: every stroke one LED wider, and every glyph with it. "M" and "W" are
// drawn by hand, three LEDs wider (test_m_w_and_n_have_all_their_strokes).
static void test_bold_text_is_one_led_wider_per_glyph() {
    TEST_ASSERT_EQUAL_INT(textWidth("A", kWide) + 1, textWidth("A", kWideBold));
    TEST_ASSERT_EQUAL_INT(textWidth("Bus", kWide) + 3, textWidth("Bus", kWideBold));
    TEST_ASSERT_EQUAL_INT(textWidth("Min", kWide) + 3 + 2, textWidth("Min", kWideBold));
    TEST_ASSERT_EQUAL_INT(textWidth("Köln", kWide) + 4, textWidth("Köln", kWideBold));
    TEST_ASSERT_EQUAL_INT(0, textWidth("", kWideBold));
    TEST_ASSERT_EQUAL_INT(7, textHeight(kWideBold));

    // The plain glyph and the same glyph one LED further right, nothing else.
    for (const char* text : {"A", "i", "N", "ü", "1", "."}) {
        Frame plain, shifted, bold;
        drawText(plain, text, 0, 0, 0xFFFF, kWide);
        drawText(shifted, text, 1, 0, 0xFFFF, kWide);
        drawText(bold, text, 0, 0, 0xFFFF, kWideBold);
        for (int y = 0; y < kHeight; y++) {
            for (int x = 0; x < kWidth; x++) {
                const bool expected = plain.get(x, y) != kBlack || shifted.get(x, y) != kBlack;
                TEST_ASSERT_EQUAL_MESSAGE(expected, bold.get(x, y) != kBlack, text);
            }
        }
    }
    // Glyphs keep one dark column between them.
    Frame f;
    drawText(f, "HH", 0, 0, 0xFFFF, kWideBold);
    TEST_ASSERT_TRUE(columnLit(f, 5));
    TEST_ASSERT_FALSE(columnLit(f, 6));
    TEST_ASSERT_TRUE(columnLit(f, 7));
}

static void test_caps_draw_lower_case_as_capitals() {
    Frame lower, upper;
    drawText(lower, "Köln Süd, äöü xyz 12", 0, 0, 0xFFFF, kWideCaps);
    drawText(upper, "KÖLN SÜD, ÄÖÜ XYZ 12", 0, 0, 0xFFFF, kWide);
    TEST_ASSERT_TRUE(sameFrame(lower, upper));
    TEST_ASSERT_EQUAL_INT(textWidth("KÖLN SÜD", kWide), textWidth("Köln Süd", kWideCaps));
    // "ß" has no capital in the font and stays.
    Frame eszett, plain;
    drawText(eszett, "ß", 0, 0, 0xFFFF, kWideCaps);
    drawText(plain, "ß", 0, 0, 0xFFFF, kWide);
    TEST_ASSERT_TRUE(sameFrame(eszett, plain));
    // Bold capitals are both.
    Frame boldCaps, boldUpper;
    drawText(boldCaps, "Schlump", 0, 0, 0xFFFF, kWideBoldCaps);
    drawText(boldUpper, "SCHLUMP", 0, 0, 0xFFFF, kWideBold);
    TEST_ASSERT_TRUE(sameFrame(boldCaps, boldUpper));
    // A cut text is cut by its width in capitals.
    Frame cut;
    const int width = drawTextFitted(cut, "bockenheimer warte", 60, 0, 0, 0xFFFF, kWideCaps);
    TEST_ASSERT_TRUE(width <= 60);
    TEST_ASSERT_TRUE(rightEdge(cut) < 60);
}

// ===== the designs of other networks =====

// What a row can say about its time; the last entry stands for a cancelled
// departure.
static const int kCancelledState = -1000;
static const int kTimeStates[] = {-1, 0, 1, 7, 12, 28, 105, 1000, kCancelledState};

static DepartureView depInState(const char* line, const char* direction, int state) {
    DepartureView d = dep(line, direction, state == kCancelledState ? 7 : state);
    d.cancelled = state == kCancelledState;
    return d;
}

static TextStyle lineStyleOf(Style style) {
    if (style == Style::Kvb || style == Style::Mvg) return kNarrow;
    if (style == Style::Vgf) return kWideCaps;
    return kWide;
}

// Whatever the destination, the line and the state of a departure, in any
// row: the destination changes nothing but its own place, and keeps two
// empty columns to whatever stands left and right of it on its line.
static void test_network_destinations_keep_clear_of_line_and_time() {
    static const char* const kDirections[] = {
        "S+U Rathaus Spandau",
        "Sonnenallee/Baumschulenstr.",
        "S Königs Wusterhausen über Flughafen BER Terminal 1-2",
        "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
        "A B C D E F G H I J K L M N O P Q R S T U V W X Y Z",
        "Ä",
    };
    static const char* const kLines[] = {"", "U7", "M41", "RE66", "ICE 1578",
                                         "Schnellbus X11 Express über Flughafen"};
    static const int kMinutes[] = {-1, 0, 1, 7, 28, 125, 1000, kCancelledState};

    std::vector<std::string> directions(std::begin(kDirections), std::end(kDirections));
    for (const std::string& text : destinationsOfEveryWidth()) directions.push_back(text);

    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        for (int clocked = 0; clocked < 2; clocked++) {
            const FrameState state = clocked ? clockAt(23, 58, 0, 4, 31, 12, 2026) : kIdle;
            for (int row = 0; row < rowsFor(style); row++) {
                for (const char* line : kLines) {
                    for (int minutes : kMinutes) {
                        DepartureView rows[kMaxRows] = {dep("U1", "Vorher", 5), dep("U2", "Davor", 6),
                                                        dep("U3", "Zuvor", 7), dep("U4", "Eher", 8)};
                        DepartureView& d = rows[row];
                        d = dep(line, "", minutes == kCancelledState ? 7 : minutes);
                        d.cancelled = minutes == kCancelledState;
                        if (clocked) {
                            d.hasTime = true;
                            d.hour = 23;
                            d.minute = 59;
                            d.delaySeconds = minutes == 28 ? 300 : 0;
                        }

                        // Without a destination: everything else on the panel.
                        Frame bare;
                        renderDepartures(bare, s, rows, row + 1, state);

                        // With the clock set the fixed texts are enough.
                        const size_t tried = clocked ? std::size(kDirections) : directions.size();
                        for (size_t i = 0; i < tried; i++) {
                            d.direction = directions[i].c_str();
                            Frame f;
                            renderDepartures(f, s, rows, row + 1, state);
                            const std::string what = std::string(styleId(style)) + " / row " +
                                                     std::to_string(row) + " / " + line + " / " +
                                                     std::to_string(minutes) + " / " +
                                                     d.direction;

                            int x0 = kWidth, x1 = -1, y0 = kHeight, y1 = -1;
                            for (int y = 0; y < kHeight; y++) {
                                for (int x = 0; x < kWidth; x++) {
                                    if (f.get(x, y) == bare.get(x, y)) continue;
                                    if (x < x0) x0 = x;
                                    if (x > x1) x1 = x;
                                    if (y < y0) y0 = y;
                                    if (y > y1) y1 = y;
                                }
                            }
                            if (x1 < 0) continue;  // no room for any of it
                            // One line of text, never more.
                            TEST_ASSERT_TRUE_MESSAGE(y1 - y0 < 14, what.c_str());
                            const Color paper = paperOfRows(bare, y0, y1);
                            for (int y = y0; y <= y1; y++) {
                                for (int x = x0 - 2; x <= x1 + 2; x++) {
                                    if (x < 0 || x >= kWidth) continue;
                                    TEST_ASSERT_EQUAL_HEX16_MESSAGE(paper, bare.get(x, y),
                                                                    what.c_str());
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

// A label of nine characters is drawn whole in every row of every design,
// whatever the row says about its time. The one exception: Wuppertal's short
// rows have no room for it beside "fällt aus".
static void test_network_designs_draw_nine_character_lines_whole() {
    static const char* const kLabels[] = {"WWWWWWWWW", "TGV 98765", "ICE 10056", "RE 123456"};
    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        for (int row = 0; row < rowsFor(style); row++) {
            for (const char* label : kLabels) {
                for (const char* direction : {"", "Hamburg-Altona"}) {
                    for (int state : kTimeStates) {
                        for (int clocked = 0; clocked < 2; clocked++) {
                            DepartureView rows[kMaxRows] = {dep("U1", "A", 5), dep("U2", "B", 6),
                                                            dep("U3", "C", 7), dep("U4", "D", 8)};
                            rows[row] = depInState(label, direction, state);
                            if (clocked) {
                                rows[row].hasTime = true;
                                rows[row].hour = 19;
                                rows[row].minute = 15;
                                rows[row].delaySeconds = state == 28 ? 300 : 0;
                            }
                            Frame f;
                            renderDepartures(f, s, rows, row + 1, clocked ? clockAt(19, 3) : kIdle);
                            const std::string what = std::string(styleId(style)) + " / " + label +
                                                     " / " + std::to_string(state);
                            if (style == Style::Schwebebahn && state == kCancelledState) continue;
                            // Frankfurt writes capitals: the same label, as that
                            // design draws it. findText() wants two dark columns
                            // either side of it.
                            TEST_ASSERT_TRUE_MESSAGE(findText(f, label, lineStyleOf(style)),
                                                     what.c_str());
                        }
                    }
                }
            }
        }
    }
}

// The line of a row, whatever its length, keeps two empty columns to what
// stands beside it: the time, in a row without a destination. A line that
// would not is cut ("RE 12345." beside Wuppertal's "fällt aus").
//
// Told from two pictures, with the line and without: what differs belongs to
// the line (its letters, its box). Either the two columns right of all of it
// are background, or, where the line stands in a box that is there without
// it too, whatever else stands within two columns of one of its LEDs is the
// background or that box.
static void test_network_lines_keep_clear_of_the_time() {
    static const char* const kLabels[] = {"U7",        "M41",       "ICE 578",
                                          "WWWWWWWWW", "TGV 98765", "ICE 10056",
                                          "RE 123456", "Bus SEV60", "Ersatzbus",
                                          "Schnellbus X11 Express über Flughafen"};
    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        for (int clocked = 0; clocked < 2; clocked++) {
            const FrameState state = clocked ? clockAt(23, 58, 0, 4, 31, 12, 2026) : kIdle;
            for (int row = 0; row < rowsFor(style); row++) {
                for (const char* label : kLabels) {
                    for (int minutes : kTimeStates) {
                        // The rows above have lines as wide as three characters
                        // get and no destination: nothing of theirs moves with
                        // this line.
                        DepartureView rows[kMaxRows] = {dep("M10", "", 5), dep("M20", "", 6),
                                                        dep("M30", "", 7), dep("M40", "", 8)};
                        DepartureView& d = rows[row];
                        d = depInState("", "", minutes);
                        if (clocked) {
                            d.hasTime = true;
                            d.hour = 23;
                            d.minute = 59;
                            d.delaySeconds = minutes == 28 ? 300 : 0;
                        }
                        Frame bare, f;
                        renderDepartures(bare, s, rows, row + 1, state);
                        d.line = label;
                        renderDepartures(f, s, rows, row + 1, state);
                        const std::string what = std::string(styleId(style)) + " / row " +
                                                 std::to_string(row) + " / " + label + " / " +
                                                 std::to_string(minutes);

                        int x1 = -1, y0 = kHeight, y1 = -1;
                        for (int y = 0; y < kHeight; y++) {
                            for (int x = 0; x < kWidth; x++) {
                                if (f.get(x, y) == bare.get(x, y)) continue;
                                if (x > x1) x1 = x;
                                if (y < y0) y0 = y;
                                if (y > y1) y1 = y;
                            }
                        }
                        // Every design writes the line somewhere, on one line
                        // of text.
                        TEST_ASSERT_TRUE_MESSAGE(y1 >= 0, what.c_str());
                        TEST_ASSERT_TRUE_MESSAGE(y1 - y0 < 14, what.c_str());
                        const Color paper = paperOfRows(bare, y0, y1);
                        bool clearRight = true, clearAround = true;
                        for (int y = y0; y <= y1; y++) {
                            for (int x = x1 + 1; x <= x1 + 2 && x < kWidth; x++) {
                                if (f.get(x, y) != paper) clearRight = false;
                            }
                            for (int x = 0; x < kWidth; x++) {
                                if (f.get(x, y) == bare.get(x, y)) continue;
                                for (int dx : {-2, -1, 1, 2}) {
                                    const int nx = x + dx;
                                    if (nx < 0 || nx >= kWidth) continue;
                                    if (f.get(nx, y) != bare.get(nx, y)) continue;  // the line's
                                    const Color beside = f.get(nx, y);
                                    if (beside != paper && beside != bare.get(x, y)) {
                                        clearAround = false;
                                    }
                                }
                            }
                        }
                        TEST_ASSERT_TRUE_MESSAGE(clearRight || clearAround, what.c_str());
                    }
                }
            }
        }
    }
}

// "S+U Rathaus Spandau": the mark for the kind of station goes when the
// destination does not fit with it, and stays when it does. In every design
// and in both of its first rows.
static void test_network_designs_drop_the_station_mark_when_room_is_short() {
    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        for (int row = 0; row < 2; row++) {
            bool kept = false, dropped = false, keptAfterDropped = false;
            for (const std::string& body : destinationsOfEveryWidth()) {
                const std::string marked = "S+U " + body;
                DepartureView with[2] = {dep("U1", "Vorher", 5), dep("U2", "Davor", 6)};
                DepartureView without[2] = {with[0], with[1]};
                with[row] = dep("U7", marked.c_str(), 7);
                without[row] = dep("U7", body.c_str(), 7);
                Frame a, b;
                renderDepartures(a, s, with, row + 1, kIdle);
                renderDepartures(b, s, without, row + 1, kIdle);
                if (sameFrame(a, b)) {
                    dropped = true;
                } else {
                    kept = true;
                    if (dropped) keptAfterDropped = true;
                }
            }
            const std::string what = std::string(styleId(style)) + " / row " + std::to_string(row);
            TEST_ASSERT_TRUE_MESSAGE(kept, what.c_str());
            TEST_ASSERT_TRUE_MESSAGE(dropped, what.c_str());
            // Once it is gone it stays gone for everything wider.
            TEST_ASSERT_FALSE_MESSAGE(keptAfterDropped, what.c_str());
        }
    }
}

// A longer name is cut. It moves neither the time nor the other rows, and
// leaves room for a destination.
static void test_network_designs_cut_long_line_names() {
    const char* const kLong = "Schnellbus X11 Express über Flughafen";
    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        const DepartureView shortLine[] = {dep("U7", "", 5), dep("U8", "Wittenau", 9)};
        const DepartureView longLine[] = {dep(kLong, "", 5), dep("U8", "Wittenau", 9)};
        const DepartureView longLineTo[] = {dep(kLong, "Rom", 5), dep("U8", "Wittenau", 9)};
        Frame a, b, c;
        renderDepartures(a, s, shortLine, 2, kIdle);
        renderDepartures(b, s, longLine, 2, kIdle);
        renderDepartures(c, s, longLineTo, 2, kIdle);
        TEST_ASSERT_FALSE_MESSAGE(sameFrame(a, b), styleId(style));
        // Nothing right of the middle moved: not the time, not the clock.
        for (int y = 0; y < kHeight; y++) {
            for (int x = 70; x < kWidth; x++) {
                TEST_ASSERT_EQUAL_HEX16_MESSAGE(a.get(x, y), b.get(x, y), styleId(style));
            }
        }
        // The second row is where it was.
        TEST_ASSERT_TRUE_MESSAGE(findText(b, "Wittenau", style == Style::Vgf ? kWideCaps : kWide),
                                 styleId(style));
        // The destination is still drawn, in one of the design's letterings.
        // Wuppertal's design, which shares its width with a clock, has room
        // for its first letter only.
        bool found = false;
        for (TextStyle lettering : {kWide, kWideCaps, kWideBold, kWideBoldCaps, kBig}) {
            if (findText(c, "Rom", lettering)) found = true;
        }
        // Hamburg spaces out the letters of a short destination.
        if (style == Style::Hochbahn) found = findText(c, "M", kWideBold, 0, 9).found;
        TEST_ASSERT_FALSE_MESSAGE(sameFrame(b, c), styleId(style));
        if (style != Style::Schwebebahn) TEST_ASSERT_TRUE_MESSAGE(found, styleId(style));
    }
}

// The bottom right corner belongs to the mark for old data: three by three
// LEDs that no design touches, whatever it shows.
static void test_network_designs_keep_the_corner_free() {
    const std::string wide(40, 'W');
    static const int kMinutes[] = {-1, 0, 1, 9, 10, 99, 100, 1000};
    for (Style style : kNetworkStyles) {
        const Settings s = settingsFor(style);
        const Color paper = paperOf(style);
        for (int minutes : kMinutes) {
            for (int variant = 0; variant < 6; variant++) {
                DepartureView rows[kMaxRows];
                for (int i = 0; i < kMaxRows; i++) {
                    rows[i] = dep(variant & 1 ? "ICE 10056" : "U7", wide.c_str(), minutes);
                    if (variant == 2) rows[i].cancelled = true;
                    if (variant >= 3) rows[i] = depAt("RE 1", wide.c_str(), minutes, 23, 59);
                    if (variant == 4) rows[i].delaySeconds = 900;
                    if (variant == 5) rows[i].cancelled = true;
                }
                for (const FrameState& state : {kIdle, clockAt(23, 59, 0, 4, 31, 12, 2026)}) {
                    Frame f;
                    renderDepartures(f, s, rows, kMaxRows, state);
                    for (int y = kHeight - 3; y < kHeight; y++) {
                        for (int x = kWidth - 3; x < kWidth; x++) {
                            TEST_ASSERT_EQUAL_HEX16_MESSAGE(paper, f.get(x, y), styleId(style));
                        }
                    }
                }
            }
        }
    }
}

// Rhine-Ruhr: four rows, "sofort" and "6 Min" with the units in one column.
static void test_vrr_design() {
    const DepartureView rows[4] = {dep("U79", "Duisburg", 0), dep("707", "Unterrath", 6, "tram"),
                                   dep("834", "Belsenplatz", 12, "bus"),
                                   dep("U75", "Neuss Hbf", 105)};
    const Settings s = settingsFor(Style::Vrr);
    const Color amber = rgb24(0xFFB000);
    Frame f;
    renderDepartures(f, s, rows, 4, kIdle);
    // One colour.
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_TRUE(f.get(x, y) == kBlack || f.get(x, y) == amber);

    const int right = kWidth - 3;
    const Found now = findText(f, "sofort", kWide, 0, 8);
    TEST_ASSERT_TRUE(now);
    TEST_ASSERT_EQUAL_INT(right, now.x + textWidth("sofort", kWide));
    for (int row = 1; row < 4; row++) {
        const Found unit = findText(f, "Min", kWide, row * 8, row * 8 + 8);
        TEST_ASSERT_TRUE(unit);
        TEST_ASSERT_EQUAL_INT(right - textWidth("Min", kWide), unit.x);
        TEST_ASSERT_EQUAL_INT(row * 8, unit.y);
    }
    const Found six = findText(f, "6", kWide, 8, 16);
    TEST_ASSERT_TRUE(six);
    TEST_ASSERT_EQUAL_INT(right - textWidth("Min", kWide) - 2, six.x + textWidth("6", kWide));
    TEST_ASSERT_TRUE(findText(f, "105", kWide, 24, 32));

    // Lines at the left edge, destinations in one column.
    TEST_ASSERT_EQUAL_INT(0, mustFind(f, "U79", kWide).x);
    TEST_ASSERT_EQUAL_INT(0, mustFind(f, "707", kWide).x);
    // The originals leave a wide gap after the line.
    const int column = mustFind(f, "Duisburg", kWide).x;
    TEST_ASSERT_EQUAL_INT(textWidth("U79", kWide) + 6, column);
    TEST_ASSERT_EQUAL_INT(column, mustFind(f, "Unterrath", kWide).x);
    TEST_ASSERT_EQUAL_INT(column, mustFind(f, "Belsenplatz", kWide).x);
    TEST_ASSERT_EQUAL_INT(column, mustFind(f, "Neuss Hbf", kWide).x);

    DepartureView other[2] = {dep("U79", "Duisburg", -1), dep("707", "Unterrath", 6, "tram")};
    other[1].cancelled = true;
    renderDepartures(f, s, other, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 0, 8));
    TEST_ASSERT_TRUE(findText(f, "fällt aus", kWide, 8, 16));
}

// The destinations of a list start in one column, made for lines of two or
// three characters. A longer line pushes its own destination to the right
// and not the column of the others; a shorter one does not pull it left.
static void test_list_designs_keep_their_destination_column() {
    for (Style style : {Style::Vrr, Style::Bogestra, Style::Schwebebahn, Style::Vgf}) {
        const Settings s = settingsFor(style);
        const TextStyle lettering = style == Style::Vgf ? kWideCaps : kWide;
        const DepartureView three[2] = {dep("U7", "Rudow", 5), dep("200", "Kiez", 9)};
        const DepartureView longer[2] = {dep("U7", "Rudow", 5), dep("ICE 578", "Kiez", 9)};
        const DepartureView two[2] = {dep("U7", "Rudow", 5), dep("U8", "Kiez", 9)};
        const DepartureView one[2] = {dep("7", "Rudow", 5), dep("9", "Kiez", 9)};
        Frame a, b, c, d;
        renderDepartures(a, s, three, 2, kIdle);
        renderDepartures(b, s, longer, 2, kIdle);
        renderDepartures(c, s, two, 2, kIdle);
        renderDepartures(d, s, one, 2, kIdle);
        const int column = mustFind(a, "Rudow", lettering).x;
        TEST_ASSERT_EQUAL_INT_MESSAGE(column, mustFind(a, "Kiez", lettering).x, styleId(style));
        // One blank or more after three characters.
        TEST_ASSERT_TRUE_MESSAGE(column >= textWidth("200", lettering) + 4, styleId(style));
        TEST_ASSERT_EQUAL_INT_MESSAGE(column, mustFind(b, "Rudow", lettering).x, styleId(style));
        TEST_ASSERT_EQUAL_INT_MESSAGE(mustFind(b, "ICE 578", lettering).x +
                                          textWidth("ICE 578", lettering) + 4,
                                      mustFind(b, "Kiez", lettering).x, styleId(style));
        const int narrow = mustFind(c, "Rudow", lettering).x;
        TEST_ASSERT_TRUE_MESSAGE(narrow < column, styleId(style));
        TEST_ASSERT_EQUAL_INT_MESSAGE(narrow, mustFind(c, "Kiez", lettering).x, styleId(style));
        TEST_ASSERT_EQUAL_INT_MESSAGE(narrow, mustFind(d, "Rudow", lettering).x, styleId(style));
        TEST_ASSERT_EQUAL_INT_MESSAGE(narrow, mustFind(d, "Kiez", lettering).x, styleId(style));
    }
}

// Bochum: date and clock above a rule, then "in  3 Min" with "in" and "Min"
// each in a column.
static void test_bogestra_design() {
    const DepartureView rows[3] = {dep("308", "Hattingen Mitte", 3, "tram"),
                                   dep("U35", "Bochum Hbf", 12), dep("345", "Riemke", 0, "bus")};
    const Settings s = settingsFor(Style::Bogestra);
    const Color amber = rgb24(0xFFB000);
    Frame f;
    renderDepartures(f, s, rows, 3, clockAt(11, 31));

    const Found date = findText(f, "Sonntag, 13.01.2019", kWide, 0, 7);
    TEST_ASSERT_TRUE(date);
    TEST_ASSERT_EQUAL_INT(0, date.x);
    const Found clock = findText(f, "11:31", kWide, 0, 7);
    TEST_ASSERT_TRUE(clock);
    TEST_ASSERT_EQUAL_INT(kWidth, clock.x + textWidth("11:31", kWide));
    // The rule: the whole width, dimmer than the text.
    for (int x = 0; x < kWidth; x++) {
        TEST_ASSERT_TRUE(f.get(x, 7) != kBlack && f.get(x, 7) != amber);
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 8));
    }

    const int right = kWidth - 3;
    const int unitX = right - textWidth("Min", kWide);
    const Found in3 = findText(f, "in", kWide, 9, 16), in12 = findText(f, "in", kWide, 17, 24);
    TEST_ASSERT_TRUE(in3);
    TEST_ASSERT_TRUE(in12);
    TEST_ASSERT_EQUAL_INT(in3.x, in12.x);
    TEST_ASSERT_EQUAL_INT(unitX, findText(f, "Min", kWide, 9, 16).x);
    TEST_ASSERT_EQUAL_INT(unitX, findText(f, "Min", kWide, 17, 24).x);
    TEST_ASSERT_EQUAL_INT(unitX - 2, findText(f, "3", kWide, 9, 16).x + textWidth("3", kWide));
    TEST_ASSERT_EQUAL_INT(unitX - 2, findText(f, "12", kWide, 17, 24).x + textWidth("12", kWide));
    const Found now = findText(f, "sofort", kWide, 25, 32);
    TEST_ASSERT_TRUE(now);
    TEST_ASSERT_EQUAL_INT(right, now.x + textWidth("sofort", kWide));
    TEST_ASSERT_FALSE(findText(f, "in", kWide, 25, 32));

    // Three digits push the "in" left instead of running into it.
    const DepartureView far[1] = {dep("308", "Hattingen Mitte", 105, "tram")};
    renderDepartures(f, s, far, 1, clockAt(11, 31));
    const Found inFar = findText(f, "in", kWide, 9, 16);
    TEST_ASSERT_TRUE(inFar);
    TEST_ASSERT_TRUE(inFar.x < in3.x);
    TEST_ASSERT_TRUE(findText(f, "105", kWide, 9, 16));

    // A date that does not fit beside the clock is written shorter, never cut.
    renderDepartures(f, s, rows, 3, clockAt(23, 59, 0, 4, 31, 12, 2026));
    TEST_ASSERT_TRUE(findText(f, "Do, 31.12.26", kWide, 0, 7));
    TEST_ASSERT_TRUE(findText(f, "23:59", kWide, 0, 7));
    renderDepartures(f, s, rows, 3, clockAt(20, 15, 0, 5, 25, 12, 2026));
    TEST_ASSERT_TRUE(findText(f, "Freitag, 25.12.2026", kWide, 0, 7));
    renderDepartures(f, s, rows, 3, clockAt(20, 15, 0, 6, 26, 12, 2026));
    TEST_ASSERT_TRUE(findText(f, "Samstag, 26.12.26", kWide, 0, 7));
    // The date keeps its form all day. "11:11" is eight LEDs narrower than
    // "20:00", and the year must not jump between "2028" and "28" as the
    // clock runs: the room is measured against the widest clock time.
    const int dateRoom = kWidth - textWidth("00:00", kWide) - 4;
    for (int weekday = 0; weekday < 7; weekday++) {
        Frame first;
        bool haveFirst = false;
        for (int hour : {0, 1, 11, 20, 23}) {
            for (int minute : {0, 11, 19, 20, 48}) {
                Frame g;
                renderDepartures(g, s, rows, 3, clockAt(hour, minute, 0, weekday, 28, 8, 2028));
                char clockText[8];
                snprintf(clockText, sizeof(clockText), "%02d:%02d", hour, minute);
                const int clockX = kWidth - textWidth(clockText, kWide);
                TEST_ASSERT_EQUAL_INT(clockX, mustFind(g, clockText, kWide, 0, 7).x);
                // Four dark columns or more between date and clock.
                int dateRight = -1;
                for (int x = 0; x < clockX; x++)
                    for (int y = 0; y < 7; y++)
                        if (g.get(x, y) != kBlack) dateRight = x;
                TEST_ASSERT_TRUE(dateRight >= 0 && dateRight < dateRoom);
                TEST_ASSERT_TRUE(clockX - 1 - dateRight >= 4);
                TEST_ASSERT_TRUE(findText(g, "28.08.28", kWide, 0, 7) ||
                                 findText(g, "28.08.2028", kWide, 0, 7));
                if (!haveFirst) {
                    first = g;
                    haveFirst = true;
                }
                for (int x = 0; x < dateRoom; x++)
                    for (int y = 0; y < 7; y++)
                        TEST_ASSERT_EQUAL_HEX16(first.get(x, y), g.get(x, y));
            }
        }
    }
    // The full year wherever it fits beside any clock time.
    renderDepartures(f, s, rows, 3, clockAt(0, 0, 0, 1, 28, 8, 2028));
    TEST_ASSERT_TRUE(findText(f, "Montag, 28.08.2028", kWide, 0, 7));

    // Clock not set: dashes, and no date.
    renderDepartures(f, s, rows, 3, kIdle);
    TEST_ASSERT_TRUE(findText(f, "--:--", kWide, 0, 7));
    for (int x = 0; x < 90; x++)
        for (int y = 0; y < 7; y++) TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, y));
}

// Wuppertal: two rows with "3 min", a line down the panel and a big clock
// whose colon blinks.
static void test_schwebebahn_design() {
    const DepartureView rows[2] = {dep("60", "Vohwinkel", 3, "suburban"),
                                   dep("60", "Oberbarmen", 0, "suburban")};
    const Settings s = settingsFor(Style::Schwebebahn);
    const Color orange = rgb24(0xFF8A20);
    Frame f;
    renderDepartures(f, s, rows, 2, clockAt(19, 3));
    for (int y = 0; y < kHeight; y++) {
        TEST_ASSERT_EQUAL_HEX16(orange, f.get(99, y));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(97, y));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(98, y));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(100, y));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(101, y));
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_TRUE(f.get(x, y) == kBlack || f.get(x, y) == orange);
    }
    const Found unit = findText(f, "min", kWide, 0, 16);
    TEST_ASSERT_TRUE(unit);
    TEST_ASSERT_EQUAL_INT(97, unit.x + textWidth("min", kWide));
    // Three dark LEDs before the unit: "3 min", as the original spaces it.
    TEST_ASSERT_EQUAL_INT(97 - textWidth("min", kWide) - 3,
                          findText(f, "3", kWide, 0, 16).x + textWidth("3", kWide));
    TEST_ASSERT_TRUE(findText(f, "sofort", kWide, 16, 32));
    TEST_ASSERT_EQUAL_INT(0, mustFind(f, "60", kWide, 0, 16).x);
    const int column = mustFind(f, "Vohwinkel", kWide).x;
    TEST_ASSERT_EQUAL_INT(textWidth("60", kWide) + 4, column);

    // A stop of one line, as every stop of the suspension railway: no line,
    // as on the original, and "Oberbarmen" fits beside "sofort".
    FrameState oneLine = clockAt(19, 3);
    oneLine.singleLine = true;
    Frame g;
    renderDepartures(g, s, rows, 2, oneLine);
    TEST_ASSERT_FALSE(findText(g, "60", kWide));
    TEST_ASSERT_EQUAL_INT(0, mustFind(g, "Vohwinkel", kWide).x);
    const Found far = mustFind(g, "Oberbarmen", kWide, 16, 32);
    const Found now = mustFind(g, "sofort", kWide, 16, 32);
    TEST_ASSERT_EQUAL_INT(0, far.x);
    TEST_ASSERT_EQUAL_INT(97, now.x + textWidth("sofort", kWide));
    TEST_ASSERT_TRUE(now.x - (far.x + textWidth("Oberbarmen", kWide)) >= 3);
    for (int x = 97; x < kWidth; x++)
        for (int y = 0; y < kHeight; y++) TEST_ASSERT_EQUAL_HEX16(f.get(x, y), g.get(x, y));

    // The clock: four digits, each five LEDs wide and ten high, with a gap
    // for the colon, up to the edge of the panel. Nothing of it above, below
    // or between the digits.
    auto cell = [](const Frame& frame, int x0) {
        int lit = 0;
        for (int y = 11; y < 21; y++)
            for (int x = x0; x < x0 + 5; x++)
                if (frame.get(x, y) != kBlack) lit++;
        return lit;
    };
    const int cells[4] = {102, 108, 117, 123};
    for (int x0 : cells) TEST_ASSERT_TRUE(cell(f, x0) >= 20);
    for (int x = 100; x < kWidth; x++) {
        for (int y = 0; y < kHeight; y++) {
            if (y >= 11 && y < 21) continue;
            TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, y));
        }
    }
    for (int y = 11; y < 21; y++) {
        for (int x : {100, 101, 107, 113, 116, 122}) TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, y));
    }
    // Every digit has its own picture, the same one in every place, with
    // strokes two LEDs wide: no LED of a digit stands alone in its row.
    for (int a = 0; a < 10; a++) {
        Frame one, other;
        renderDepartures(one, s, rows, 2, clockAt(a, a * 11 % 60));
        TEST_ASSERT_TRUE(cell(one, 102) >= 20);  // a leading zero is written
        for (int b = a + 1; b < 10; b++) {
            renderDepartures(other, s, rows, 2, clockAt(b, a * 11 % 60));
            int differ = 0;
            for (int y = 11; y < 21; y++)
                for (int x = 108; x < 113; x++) differ += one.get(x, y) != other.get(x, y);
            TEST_ASSERT_TRUE(differ >= 4);
        }
        Frame hours, minutes;
        renderDepartures(hours, s, rows, 2, clockAt(a, 0));
        renderDepartures(minutes, s, rows, 2, clockAt(0, a));
        for (int y = 11; y < 21; y++) {
            for (int x = 0; x < 5; x++) {
                TEST_ASSERT_EQUAL_HEX16(hours.get(108 + x, y), minutes.get(123 + x, y));
                if (hours.get(108 + x, y) == kBlack) continue;
                const bool left = x > 0 && hours.get(108 + x - 1, y) != kBlack;
                const bool right = x < 4 && hours.get(108 + x + 1, y) != kBlack;
                TEST_ASSERT_TRUE(left || right);
            }
        }
    }

    // The four places show the time: each has the picture of its digit, the
    // one the last place has at that minute.
    auto sameCell = [](const Frame& a, int ax, const Frame& b, int bx) {
        for (int y = 11; y < 21; y++)
            for (int x = 0; x < 5; x++)
                if (a.get(ax + x, y) != b.get(bx + x, y)) return false;
        return true;
    };
    Frame digit[10];
    for (int a = 0; a < 10; a++) renderDepartures(digit[a], s, rows, 2, clockAt(0, a));
    static const int kTimes[][2] = {{19, 3}, {1, 0}, {23, 59}, {7, 40}, {10, 28}, {16, 55}, {0, 0}};
    for (const auto& time : kTimes) {
        Frame at;
        renderDepartures(at, s, rows, 2, clockAt(time[0], time[1]));
        TEST_ASSERT_TRUE(sameCell(at, 102, digit[time[0] / 10], 123));
        TEST_ASSERT_TRUE(sameCell(at, 108, digit[time[0] % 10], 123));
        TEST_ASSERT_TRUE(sameCell(at, 117, digit[time[1] / 10], 123));
        TEST_ASSERT_TRUE(sameCell(at, 123, digit[time[1] % 10], 123));
    }

    // "fällt aus" takes half the row: a line of nine characters is cut in
    // front of it, where it would otherwise run into the words.
    DepartureView longLine[1] = {dep("Ersatzbus", "Vohwinkel", 7, "bus")};
    longLine[0].cancelled = true;
    Frame cut;
    renderDepartures(cut, s, longLine, 1, clockAt(19, 3));
    const Found words = mustFind(cut, "fällt aus", kWide, 0, 16);
    TEST_ASSERT_EQUAL_INT(97, words.x + textWidth("fällt aus", kWide));
    TEST_ASSERT_FALSE(findText(cut, "Ersatzbus", kWide));
    int lineRight = -1;
    for (int x = 0; x < words.x; x++)
        for (int y = 0; y < 16; y++)
            if (cut.get(x, y) != kBlack) lineRight = x;
    TEST_ASSERT_TRUE(lineRight > 30);                 // most of the line is there
    TEST_ASSERT_TRUE(words.x - 1 - lineRight >= 3);   // and stands apart

    // The colon: lit for half a second, dark for the next, lit in a picture
    // that has to stand for a while.
    auto colon = [](const Frame& frame) {
        int lit = 0;
        for (int y = 11; y < 21; y++)
            for (int x = 114; x < 116; x++)
                if (frame.get(x, y) != kBlack) lit++;
        return lit;
    };
    TEST_ASSERT_EQUAL_INT(8, colon(f));
    Frame dark, held;
    renderDepartures(dark, s, rows, 2, clockAt(19, 3, 500));
    TEST_ASSERT_EQUAL_INT(0, colon(dark));
    TEST_ASSERT_EQUAL_INT(8, differingPixels(f, dark));
    FrameState steady = clockAt(19, 3, 500);
    steady.steady = true;
    renderDepartures(held, s, rows, 2, steady);
    TEST_ASSERT_TRUE(sameFrame(f, held));

    // Clock not set: a dash for each digit.
    Frame unset;
    renderDepartures(unset, s, rows, 2, kIdle);
    for (int x0 : cells) {
        TEST_ASSERT_EQUAL_INT(10, cell(unset, x0));
        for (int x = x0; x < x0 + 5; x++) {
            TEST_ASSERT_EQUAL_HEX16(orange, unset.get(x, 15));
            TEST_ASSERT_EQUAL_HEX16(orange, unset.get(x, 16));
        }
    }
}

// Köln: white on black and dark blue rows, the line in a light box, and the
// row of a tram that is leaving turned round.
static void test_kvb_design() {
    const DepartureView rows[3] = {dep("18", "Thielenbruch", 0, "tram"), dep("16", "Niehl", 4, "tram"),
                                   dep("142", "Ubierring", 11, "bus")};
    Settings s = settingsFor(Style::Kvb);
    const Color white = rgb24(0xFFFFFF), stripe = rgb24(0x0C1A50), box = rgb24(0xDCE4F5),
                light = rgb24(0x8A92AA);
    Frame f;
    renderDepartures(f, s, rows, 3, kIdle);

    // First row: dark on light, "Sofort" with a capital.
    int lightLeds = 0;
    for (int y = 0; y < 10; y++)
        for (int x = 0; x < kWidth; x++)
            if (f.get(x, y) == light) lightLeds++;
    TEST_ASSERT_TRUE(lightLeds > 900);
    const Found now = findText(f, "Sofort", kWide, 0, 10);
    TEST_ASSERT_TRUE(now);
    TEST_ASSERT_EQUAL_HEX16(kBlack, now.ink);
    TEST_ASSERT_EQUAL_INT(kWidth - 1, now.x + textWidth("Sofort", kWide));
    TEST_ASSERT_EQUAL_HEX16(kBlack, findText(f, "Thielenbruch", kWide, 0, 10).ink);
    TEST_ASSERT_EQUAL_HEX16(kBlack, findText(f, "18", kNarrow, 0, 10).ink);

    // Its box is only an outline, with rounded corners.
    for (int x = 1; x < 18; x++) {
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 0));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 8));
    }
    for (int y = 1; y < 8; y++) {
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(0, y));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(18, y));
    }
    TEST_ASSERT_EQUAL_HEX16(light, f.get(0, 0));
    TEST_ASSERT_EQUAL_HEX16(light, f.get(1, 1));
    TEST_ASSERT_EQUAL_HEX16(light, f.get(19, 4));

    // Second row: on black, as on the photograph, where a black row follows
    // the light one. The line dark in its light box.
    for (int y = 10; y < 20; y++) TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(kWidth - 1, y));
    const Found line = findText(f, "16", kNarrow, 10, 20);
    TEST_ASSERT_TRUE(line);
    TEST_ASSERT_EQUAL_HEX16(kBlack, line.ink);
    TEST_ASSERT_EQUAL_HEX16(box, f.get(line.x - 1, line.y));
    TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(0, 10));  // rounded corner
    TEST_ASSERT_EQUAL_HEX16(box, f.get(1, 10));
    const Found unit = findText(f, "Min", kWide, 10, 20);
    TEST_ASSERT_TRUE(unit);
    TEST_ASSERT_EQUAL_HEX16(white, unit.ink);
    TEST_ASSERT_EQUAL_INT(kWidth - 1, unit.x + textWidth("Min", kWide));
    TEST_ASSERT_EQUAL_INT(unit.x - 3, findText(f, "4", kWide, 10, 20).x + textWidth("4", kWide));
    TEST_ASSERT_EQUAL_HEX16(white, findText(f, "Niehl", kWide, 10, 20).ink);

    // Third row: on the dark blue stripe. A three-digit line fits its box.
    // The stripe ends with the box, above the mark for old data.
    TEST_ASSERT_EQUAL_HEX16(stripe, f.get(kWidth - 1, 25));
    TEST_ASSERT_EQUAL_HEX16(stripe, f.get(0, 20));  // rounded corner
    TEST_ASSERT_TRUE(findText(f, "142", kNarrow, 20, 30));
    TEST_ASSERT_TRUE(findText(f, "Ubierring", kWide, 20, 30));
    for (int x = 0; x < kWidth; x++) {
        const Color bottom = f.get(x, 28);  // of the stripe, and of the box in it
        TEST_ASSERT_TRUE(bottom == stripe || (x >= 1 && x < 18 && bottom == box));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 29));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 30));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 31));
    }

    // The destinations stand in one column, also on the row that is leaving:
    // its wider outline does not push a line of three characters' destination
    // away, and a longer line's by one LED only.
    for (const char* name : {"1", "18", "M41", "SB40"}) {
        const DepartureView leaving[1] = {dep(name, "Bensberg", 0, "tram")};
        const DepartureView coming[1] = {dep(name, "Bensberg", 1, "tram")};
        Frame a, b;
        renderDepartures(a, s, leaving, 1, kIdle);
        renderDepartures(b, s, coming, 1, kIdle);
        const int moved = mustFind(a, "Bensberg", kWide, 0, 10).x - mustFind(b, "Bensberg", kWide, 0, 10).x;
        TEST_ASSERT_EQUAL_INT_MESSAGE(strlen(name) > 3 ? 1 : 0, moved, name);
        // Two light LEDs, at least, between the outline and the destination.
        const int start = mustFind(a, "Bensberg", kWide, 0, 10).x;
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(light, a.get(start - 1, 4), name);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(light, a.get(start - 2, 4), name);
        if (textWidth(name, kNarrow) >= textWidth("000", kNarrow)) {
            TEST_ASSERT_EQUAL_HEX16_MESSAGE(kBlack, a.get(start - 3, 4), name);
        }
    }
    TEST_ASSERT_EQUAL_INT(22, mustFind(f, "Thielenbruch", kWide, 0, 10).x);
    TEST_ASSERT_EQUAL_INT(22, mustFind(f, "Niehl", kWide, 10, 20).x);
    TEST_ASSERT_EQUAL_INT(22, mustFind(f, "Ubierring", kWide, 20, 30).x);

    // The stripes are there with fewer departures too, the first under a
    // row that is not leaving: the panel keeps its look.
    Frame one;
    renderDepartures(one, s, rows + 1, 1, kIdle);
    TEST_ASSERT_EQUAL_HEX16(stripe, one.get(kWidth - 1, 5));
    TEST_ASSERT_EQUAL_HEX16(kBlack, one.get(60, 15));
    TEST_ASSERT_EQUAL_HEX16(stripe, one.get(60, 25));

    // The light row in the last place ends a row of LEDs earlier, above the
    // mark for old data.
    const DepartureView last[3] = {rows[1], rows[2], rows[0]};
    renderDepartures(f, s, last, 3, kIdle);
    TEST_ASSERT_EQUAL_HEX16(light, f.get(100, 28));
    for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 29));

    // Blinking takes the whole light row away: its stripe is what is left.
    s.blinkArriving = true;
    Frame off;
    renderDepartures(off, s, rows, 3, FrameState{500, false});
    for (int y = 0; y < 10; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(stripe, off.get(x, y));
}

// München: white on blue, "Min." above a rule, bare minutes, the line in a
// box of its colour.
static void test_mvg_design() {
    const DepartureView rows[2] = {dep("U3", "Moosach", 0), dep("U6", "Garching", 7)};
    const Settings s = settingsFor(Style::Mvg);
    const Color white = rgb24(0xFFFFFF), blue = rgb24(0x000070);
    Frame f;
    renderDepartures(f, s, rows, 2, kIdle);

    const int right = kWidth - 2;
    const Found head = findText(f, "Min.", kWide, 0, 8);
    TEST_ASSERT_TRUE(head);
    TEST_ASSERT_EQUAL_INT(right, head.x + textWidth("Min.", kWide));
    TEST_ASSERT_EQUAL_HEX16(white, head.ink);
    for (int x = 1; x < kWidth - 1; x++) TEST_ASSERT_EQUAL_HEX16(white, f.get(x, 8));
    TEST_ASSERT_EQUAL_HEX16(blue, f.get(0, 8));
    TEST_ASSERT_EQUAL_HEX16(blue, f.get(kWidth - 1, 8));
    for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(blue, f.get(x, 9));

    // A train that is leaving has 0 minutes. No unit in the rows.
    const Found zero = findText(f, "0", kWide, 10, 20), seven = findText(f, "7", kWide, 20, 32);
    TEST_ASSERT_TRUE(zero);
    TEST_ASSERT_TRUE(seven);
    TEST_ASSERT_EQUAL_INT(right, zero.x + textWidth("0", kWide));
    TEST_ASSERT_EQUAL_INT(right, seven.x + textWidth("7", kWide));
    TEST_ASSERT_FALSE(findText(f, "Min", kWide, 9, 32));
    TEST_ASSERT_FALSE(findText(f, "sofort", kWide));

    // The boxes in München's colours, the line in the narrow font.
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xEC6725), f.get(1, 10));
    TEST_ASSERT_EQUAL_HEX16(rgb24(0x0065AE), f.get(1, 21));
    TEST_ASSERT_EQUAL_HEX16(blue, f.get(0, 12));
    // White on every one of München's line colours, as on the original, also
    // on the orange of the U3.
    TEST_ASSERT_EQUAL_HEX16(white, mustFind(f, "U3", kNarrow, 10, 20).ink);
    TEST_ASSERT_EQUAL_HEX16(white, mustFind(f, "U6", kNarrow, 20, 32).ink);
    TEST_ASSERT_EQUAL_HEX16(white, findText(f, "Moosach", kWide).ink);
    TEST_ASSERT_TRUE(findText(f, "Garching", kWide));
    for (const char* line : {"U1", "U2", "U4", "U5", "U7", "U8"}) {
        const DepartureView one[1] = {dep(line, "Messestadt", 4)};
        Frame g;
        renderDepartures(g, s, one, 1, kIdle);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(white, mustFind(g, line, kNarrow, 10, 20).ink, line);
    }
    // Black only where white cannot be read: on the yellow of a line the
    // design has no colour for.
    const DepartureView odd[1] = {dep("X9", "Messestadt", 4, "spaceship")};
    Frame light;
    renderDepartures(light, s, odd, 1, kIdle);
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xFFCC00), light.get(1, 10));
    TEST_ASSERT_EQUAL_HEX16(kBlack, mustFind(light, "X9", kNarrow, 10, 20).ink);

    // The boxes are equally wide and the destinations start in one column,
    // as wide as a line of three characters needs. A longer line widens only
    // its own box.
    const int twoChars = 1 + textWidth("00", kNarrow) + 4 + 3;
    const int threeChars = 1 + textWidth("000", kNarrow) + 4 + 3;
    TEST_ASSERT_EQUAL_INT(twoChars, mustFind(f, "Moosach", kWide).x);
    TEST_ASSERT_EQUAL_INT(twoChars, mustFind(f, "Garching", kWide).x);
    // Never narrower than two characters: lines of one character get the
    // same box, the digit in its middle.
    const DepartureView single[2] = {dep("1", "Garching", 7), dep("7", "Giesing", 9)};
    Frame ones;
    renderDepartures(ones, s, single, 2, kIdle);
    TEST_ASSERT_EQUAL_INT(twoChars, mustFind(ones, "Garching", kWide).x);
    TEST_ASSERT_EQUAL_INT(twoChars, mustFind(ones, "Giesing", kWide).x);
    const Found digit = mustFind(ones, "7", kNarrow, 20, 32);
    const int before = digit.x - 1;
    const int after = (twoChars - 3) - (digit.x + textWidth("7", kNarrow));
    TEST_ASSERT_TRUE(before > 0 && after > 0 && abs(before - after) <= 1);
    const DepartureView mixed[2] = {dep("U6", "Garching", 7), dep("150", "Giesing", 9, "bus")};
    renderDepartures(light, s, mixed, 2, kIdle);
    TEST_ASSERT_EQUAL_INT(threeChars, mustFind(light, "Garching", kWide).x);
    TEST_ASSERT_EQUAL_INT(threeChars, mustFind(light, "Giesing", kWide).x);
    const Color u6 = rgb24(0x0065AE), bus = rgb24(0x9B2790);
    for (int x = 1; x < threeChars - 3; x++) {
        TEST_ASSERT_TRUE(light.get(x, 10) == u6);
        TEST_ASSERT_TRUE(light.get(x, 21) == bus);
    }
    TEST_ASSERT_EQUAL_HEX16(blue, light.get(threeChars - 3, 10));
    // The shorter name stands in the middle of its box.
    const Found centred = mustFind(light, "U6", kNarrow, 10, 20);
    TEST_ASSERT_TRUE(abs((centred.x - 1) - (threeChars - 3 - centred.x - textWidth("U6", kNarrow))) <= 1);
    const DepartureView longer[2] = {dep("U6", "Garching", 7), dep("ICE 578", "Kiel", 9, "express")};
    renderDepartures(light, s, longer, 2, kIdle);
    TEST_ASSERT_EQUAL_INT(threeChars, mustFind(light, "Garching", kWide).x);
    TEST_ASSERT_EQUAL_INT(1 + textWidth("ICE 578", kNarrow) + 4 + 3, mustFind(light, "Kiel", kWide).x);
    // An "M" is an LED wider than the other characters. The boxes still end
    // in one column.
    const DepartureView metro[2] = {dep("U6", "Garching", 7), dep("M41", "Giesing", 9, "bus")};
    renderDepartures(light, s, metro, 2, kIdle);
    TEST_ASSERT_EQUAL_INT(threeChars + 1, mustFind(light, "Garching", kWide).x);
    TEST_ASSERT_EQUAL_INT(threeChars + 1, mustFind(light, "Giesing", kWide).x);
    // The column does not move while a row blinks.
    Settings blinking = s;
    blinking.blinkArriving = true;
    const DepartureView leaving[2] = {dep("U6", "Garching", 7), dep("150", "Giesing", 0, "bus")};
    renderDepartures(light, blinking, leaving, 2, FrameState{500, false});
    TEST_ASSERT_FALSE(findText(light, "Giesing", kWide));
    TEST_ASSERT_EQUAL_INT(threeChars, mustFind(light, "Garching", kWide).x);

    TEST_ASSERT_EQUAL_HEX32(0x52822F, lineColorMvg24("subway", "U1"));
    TEST_ASSERT_EQUAL_HEX32(0xC20831, lineColorMvg24("subway", "U2"));
    TEST_ASSERT_EQUAL_HEX32(0xEC6725, lineColorMvg24("subway", "U3"));
    TEST_ASSERT_EQUAL_HEX32(0x00A984, lineColorMvg24("subway", "U4"));
    TEST_ASSERT_EQUAL_HEX32(0xBC7A00, lineColorMvg24("subway", "U5"));
    TEST_ASSERT_EQUAL_HEX32(0x0065AE, lineColorMvg24("subway", "U6"));
    TEST_ASSERT_EQUAL_HEX32(0x52822F, lineColorMvg24("subway", "U7"));
    TEST_ASSERT_EQUAL_HEX32(0xC20831, lineColorMvg24("subway", "U8"));
    // Anything else has the colour of its kind of vehicle. Berlin's colours
    // stay out of it: München has an S1 and an S8 of its own.
    TEST_ASSERT_EQUAL_HEX32(lineColor24("bus", "58"), lineColorMvg24("bus", "58"));
    TEST_ASSERT_EQUAL_HEX32(0x0060AA, lineColorMvg24("subway", "U9"));
    for (const char* line : {"S1", "S2", "S3", "S7", "S8", "S41", "S20"}) {
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x008D4F, lineColorMvg24("suburban", line), line);
    }
    TEST_ASSERT_EQUAL_HEX32(lineColor24(nullptr, nullptr), lineColorMvg24(nullptr, nullptr));
    TEST_ASSERT_EQUAL_HEX32(lineColor24("subway", ""), lineColorMvg24("subway", ""));
    TEST_ASSERT_EQUAL_HEX32(lineColor24("subway", "U30"), lineColorMvg24("subway", "U30"));

    DepartureView other[2] = {dep("U3", "Moosach", -1), dep("U6", "Garching", 7)};
    other[1].cancelled = true;
    renderDepartures(f, s, other, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 10, 20));
    TEST_ASSERT_TRUE(findText(f, "fällt aus", kWide, 20, 32));
}

// Hamburg: one train with its destination in bold capitals between the box
// of its line and two green rules, the train after it between the rules.
static void test_hochbahn_design() {
    Settings s = settingsFor(Style::Hochbahn);
    const Color red = rgb24(0xFF1428), green = rgb24(0x78D214), boxColor = rgb24(0xFF3C14),
                thin = rgb24(0xFF5A1E);
    const DepartureView rows[2] = {dep("U3", "Barmbek", 5), dep("U1", "Ohlsdorf", 9)};
    Frame f;
    renderDepartures(f, s, rows, 2, kIdle);
    const int boxEnd = textWidth("U3", kWide) + 4;
    for (int x = 0; x < kWidth; x++) {
        TEST_ASSERT_EQUAL_HEX16(green, f.get(x, 10));
        TEST_ASSERT_EQUAL_HEX16(green, f.get(x, 22));
        // The box of the line stands on the upper rule, as on the original.
        TEST_ASSERT_EQUAL_HEX16(x < boxEnd ? boxColor : kBlack, f.get(x, 9));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 11));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 21));
        TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, 23));
    }
    // The line: dark in a filled box.
    const Found line = findText(f, "U3", kWide, 0, 9);
    TEST_ASSERT_TRUE(line);
    TEST_ASSERT_EQUAL_HEX16(kBlack, line.ink);
    TEST_ASSERT_EQUAL_HEX16(boxColor, f.get(0, 0));
    // A short destination: bold capitals with their letters spaced out,
    // centred in what the box leaves.
    int first = kWidth, last = -1;
    for (int x = 0; x < kWidth; x++) {
        for (int y = 0; y < 9; y++) {
            if (f.get(x, y) != red) continue;
            if (x < first) first = x;
            if (x > last) last = x;
        }
    }
    TEST_ASSERT_EQUAL_INT(textWidth("BARMBEK", kWideBold) + 6 * 3, last - first + 1);
    TEST_ASSERT_TRUE(first - (boxEnd + 3) >= 12);
    TEST_ASSERT_TRUE(abs((first - (boxEnd + 3)) - (kWidth - 1 - last)) <= 1);
    TEST_ASSERT_TRUE(findText(f, "B", kWideBold, 0, 9));
    TEST_ASSERT_FALSE(findText(f, "BARMBEK", kWideBold, 0, 9));
    // When it leaves: green, ending a tenth of the panel short of the edge.
    const Found when = findText(f, "in 5 Minuten", kWide, 23, 32);
    TEST_ASSERT_TRUE(when);
    TEST_ASSERT_EQUAL_HEX16(green, when.ink);
    TEST_ASSERT_EQUAL_INT(116, when.x + textWidth("in 5 Minuten", kWide));
    // The train after it, in thinner letters between the rules.
    const Found next = findText(f, "Ohlsdorf", kWide, 11, 22);
    TEST_ASSERT_TRUE(next);
    TEST_ASSERT_EQUAL_HEX16(thin, next.ink);
    TEST_ASSERT_EQUAL_INT(0, findText(f, "U1", kWide, 11, 22).x);
    const Found unit = findText(f, "Min", kWide, 11, 22);
    TEST_ASSERT_EQUAL_INT(kWidth, unit.x + textWidth("Min", kWide));
    // A blank between number and unit: "9 Min", not "9Min".
    TEST_ASSERT_EQUAL_INT(unit.x - 3, findText(f, "9", kWide, 11, 22).x + textWidth("9", kWide));

    // Longer destinations: bold without the spacing, then thin capitals
    // where they save the whole name. Each centred as long as it fits. One
    // that is too long even for the thin letters stays bold and is cut.
    const int roomLeft = textWidth("U1", kWide) + 4 + 3;
    const DepartureView bold[1] = {dep("U1", "Niendorf Nord", 1)};
    renderDepartures(f, s, bold, 1, kIdle);
    const Found boldDest = mustFind(f, "NIENDORF NORD", kWideBold, 0, 9);
    TEST_ASSERT_EQUAL_INT((kWidth - roomLeft - textWidth("NIENDORF NORD", kWideBold)) / 2,
                          boldDest.x - roomLeft);
    TEST_ASSERT_TRUE(findText(f, "in 1 Minute", kWide, 23, 32));
    const DepartureView capitals[1] = {dep("U1", "Norderstedt Mitte", 1)};
    renderDepartures(f, s, capitals, 1, kIdle);
    const Found thinDest = mustFind(f, "NORDERSTEDT MITTE", kWide, 0, 9);
    TEST_ASSERT_EQUAL_HEX16(red, thinDest.ink);
    TEST_ASSERT_EQUAL_INT((kWidth - roomLeft - textWidth("NORDERSTEDT MITTE", kWide)) / 2,
                          thinDest.x - roomLeft);
    const DepartureView plain[1] = {dep("U1", "Wandsbek-Gartenstadt", 0)};
    renderDepartures(f, s, plain, 1, kIdle);
    TEST_ASSERT_TRUE(textWidth("WANDSBEK-GARTENSTADT", kWide) > kWidth - roomLeft);
    TEST_ASSERT_FALSE(findText(f, "WANDSBEK-GARTENSTADT", kWide, 0, 9));
    Frame boldCut;
    drawTextFitted(boldCut, "WANDSBEK-GARTENSTADT", kWidth - roomLeft, roomLeft, 1, red, kWideBold);
    int reds = 0, firstRed = kWidth;
    for (int x = 0; x < kWidth; x++) {
        for (int y = 0; y < 9; y++) {
            if (x >= roomLeft) TEST_ASSERT_EQUAL_HEX16(boldCut.get(x, y), f.get(x, y));
            if (f.get(x, y) != red) continue;
            reds++;
            if (x < firstRed) firstRed = x;
        }
    }
    TEST_ASSERT_TRUE(reds > 100);
    TEST_ASSERT_EQUAL_INT(roomLeft, firstRed);
    // "ß" is written as "SS": the font has no capital for it, and the small
    // one reads as a B between bold capitals.
    const DepartureView eszett[1] = {dep("U1", "Großhansdorf", 4)};
    renderDepartures(f, s, eszett, 1, kIdle);
    TEST_ASSERT_TRUE(findText(f, "GROSSHANSDORF", kWideBold, 0, 9));
    TEST_ASSERT_TRUE(findText(f, "in 4 Minuten", kWide, 23, 32));
    // The mark for the kind of station goes before the bold letters do.
    const char* const kMarked = "S+U Rathaus Spandau";
    TEST_ASSERT_TRUE(textWidth(kMarked, kWideBoldCaps) > kWidth - roomLeft);
    TEST_ASSERT_TRUE(textWidth("Rathaus Spandau", kWideBoldCaps) <= kWidth - roomLeft);
    const DepartureView marked[1] = {dep("U1", kMarked, 4)};
    renderDepartures(f, s, marked, 1, kIdle);
    TEST_ASSERT_TRUE(findText(f, "RATHAUS SPANDAU", kWideBold, 0, 9));
    renderDepartures(f, s, plain, 1, kIdle);
    const Found leaving = findText(f, "fährt sofort", kWide, 23, 32);
    TEST_ASSERT_TRUE(leaving);
    TEST_ASSERT_EQUAL_INT(116, leaving.x + textWidth("fährt sofort", kWide));

    // Only those words blink: the display has nothing else to show.
    s.blinkArriving = true;
    Frame on, off;
    renderDepartures(on, s, plain, 1, FrameState{0, false});
    renderDepartures(off, s, plain, 1, FrameState{500, false});
    TEST_ASSERT_TRUE(sameFrame(on, f));
    TEST_ASSERT_FALSE(findText(off, "fährt sofort", kWide, 23, 32));
    for (int y = 0; y < 23; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(on.get(x, y), off.get(x, y));
    for (int y = 23; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(kBlack, off.get(x, y));

    DepartureView gone[2] = {dep("U3", "Barmbek", 5), dep("U1", "Ohlsdorf", -1)};
    gone[0].cancelled = true;
    renderDepartures(f, settingsFor(Style::Hochbahn), gone, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "fällt aus", kWide, 23, 32));
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 11, 22));
    // A first train whose time is not known: dashes, no "in -1 Minuten".
    const DepartureView unknown[1] = {dep("U3", "Barmbek", -1)};
    renderDepartures(f, settingsFor(Style::Hochbahn), unknown, 1, kIdle);
    const Found dashes = mustFind(f, "--", kWide, 23, 32);
    TEST_ASSERT_EQUAL_HEX16(green, dashes.ink);
    TEST_ASSERT_EQUAL_INT(116, dashes.x + textWidth("--", kWide));
    TEST_ASSERT_FALSE(findText(f, "Minuten", kWide, 23, 32));
}

// Frankfurt: everything in yellow capitals under "NÄCHSTE ABFAHRT ... MIN",
// the minutes as bare numbers.
static void test_vgf_design() {
    const DepartureView rows[2] = {dep("U4", "Enkheim", 0), dep("U5", "Preungesheim", 3)};
    const Settings s = settingsFor(Style::Vgf);
    const Color yellow = rgb24(0xF5F02D);
    Frame f;
    renderDepartures(f, s, rows, 2, kIdle);
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_TRUE(f.get(x, y) == kBlack || f.get(x, y) == yellow);

    const Found head = findText(f, "NÄCHSTE ABFAHRT", kWideBold, 0, 8);
    TEST_ASSERT_TRUE(head);
    TEST_ASSERT_EQUAL_INT(0, head.x);
    TEST_ASSERT_EQUAL_INT(0, head.y);
    const Found unit = findText(f, "MIN", kWideBold, 0, 8);
    TEST_ASSERT_TRUE(unit);
    TEST_ASSERT_EQUAL_INT(kWidth, unit.x + textWidth("MIN", kWideBold));

    TEST_ASSERT_TRUE(findText(f, "ENKHEIM", kWide, 9, 20));
    TEST_ASSERT_TRUE(findText(f, "PREUNGESHEIM", kWide, 19, 32));
    TEST_ASSERT_FALSE(findText(f, "Preungesheim", kWide));
    const Found zero = findText(f, "0", kWide, 9, 20), three = findText(f, "3", kWide, 19, 32);
    TEST_ASSERT_TRUE(zero);
    TEST_ASSERT_TRUE(three);
    TEST_ASSERT_EQUAL_INT(kWidth, zero.x + textWidth("0", kWide));
    TEST_ASSERT_EQUAL_INT(kWidth, three.x + textWidth("3", kWide));
    // The rows: clear of the headline and of the last two rows of LEDs.
    for (int x = 0; x < kWidth; x++) {
        for (int y : {7, 8, 9, 10, 18, 19, 20, 28, 29, 30, 31}) {
            TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, y));
        }
    }

    // Lower case never shows, not in a line either.
    const DepartureView mixed[2] = {dep("Bus n8", "Südbahnhof", 12), dep("u4", "enkheim", 20)};
    const DepartureView upper[2] = {dep("BUS N8", "SÜDBAHNHOF", 12), dep("U4", "ENKHEIM", 20)};
    Frame a, b;
    renderDepartures(a, s, mixed, 2, kIdle);
    renderDepartures(b, s, upper, 2, kIdle);
    TEST_ASSERT_TRUE(sameFrame(a, b));
    // "ß" is written as "SS", as capitals want it.
    const DepartureView eszett[1] = {dep("U7", "Hausen Straße", 12)};
    renderDepartures(a, s, eszett, 1, kIdle);
    TEST_ASSERT_TRUE(findText(a, "HAUSEN STRASSE", kWide, 9, 20));
    // Also as the last letter of a name.
    const DepartureView last[1] = {dep("U7", "Am Gruß", 12)};
    renderDepartures(a, s, last, 1, kIdle);
    TEST_ASSERT_TRUE(findText(a, "AM GRUSS", kWide, 9, 20));

    DepartureView gone[2] = {dep("U4", "Enkheim", -1), dep("U5", "Preungesheim", 3)};
    gone[1].cancelled = true;
    renderDepartures(f, s, gone, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 9, 20));
    TEST_ASSERT_TRUE(findText(f, "FÄLLT AUS", kWide, 19, 32));
}

// Deutsche Bahn: white on blue, clock times, the destination big.
static void test_db_design() {
    const Settings s = settingsFor(Style::Db);
    const Color white = rgb24(0xFFFFFF), navy = rgb24(0x001448);
    const DepartureView rows[2] = {depAt("ICE 578", "Leipzig Hbf", 12, 19, 15, "express"),
                                   depAt("RE 1", "Magdeburg", 30, 19, 33, "regional")};
    // The train after the next one is written in a paler white, to stand
    // apart from the big destination right above it.
    const Color pale = rgb24(0xA4B8E6);
    Frame f;
    renderDepartures(f, s, rows, 2, clockAt(19, 3));
    for (int y = 0; y < kHeight; y++) {
        for (int x = 0; x < kWidth; x++) {
            TEST_ASSERT_TRUE(f.get(x, y) == navy || f.get(x, y) == (y < 24 ? white : pale));
        }
    }

    // On time: the time alone, top right. The train's name top left.
    const Found due = findText(f, "19:15", kWide, 0, 9);
    TEST_ASSERT_TRUE(due);
    TEST_ASSERT_EQUAL_HEX16(white, due.ink);
    TEST_ASSERT_EQUAL_INT(kWidth - 1, due.x + textWidth("19:15", kWide));
    TEST_ASSERT_EQUAL_INT(1, due.y);
    const Found name = findText(f, "ICE 578", kWide, 0, 9);
    TEST_ASSERT_TRUE(name);
    TEST_ASSERT_EQUAL_INT(1, name.x);
    // The destination in letters twice the size.
    const Found dest = findText(f, "Leipzig Hbf", kBig);
    TEST_ASSERT_TRUE(dest);
    TEST_ASSERT_EQUAL_INT(1, dest.x);
    TEST_ASSERT_EQUAL_INT(10, dest.y);
    // The train after it: time, name, destination on the bottom line.
    const Found nextDue = findText(f, "19:33", kWide, 24, 32);
    TEST_ASSERT_TRUE(nextDue);
    TEST_ASSERT_EQUAL_INT(1, nextDue.x);
    TEST_ASSERT_EQUAL_HEX16(pale, nextDue.ink);
    const Found nextName = findText(f, "RE 1", kWide, 24, 32);
    const Found nextDest = findText(f, "Magdeburg", kWide, 24, 32);
    TEST_ASSERT_TRUE(nextName);
    TEST_ASSERT_TRUE(nextDest);
    TEST_ASSERT_TRUE(nextDue.x < nextName.x && nextName.x < nextDest.x);
    // No minutes anywhere.
    TEST_ASSERT_FALSE(findText(f, "Min", kWide));

    // Late: the planned time, and the new one dark in a white box.
    DepartureView late[1] = {depAt("ICE 578", "Leipzig Hbf", 17, 19, 20, "express")};
    late[0].delaySeconds = 5 * 60;
    renderDepartures(f, s, late, 1, clockAt(19, 3));
    // In the box the colon stands free, two light LEDs either side: dark on
    // light it would run into the digits beside it.
    const Found expected = findBoxedTime(f, "19", "20", 0, 9);
    const Found planned = findText(f, "19:15", kWide, 0, 9);
    TEST_ASSERT_FALSE(findText(f, "19:20", kWide, 0, 9));
    TEST_ASSERT_TRUE(expected);
    TEST_ASSERT_TRUE(planned);
    TEST_ASSERT_EQUAL_HEX16(navy, expected.ink);
    TEST_ASSERT_EQUAL_HEX16(white, planned.ink);
    TEST_ASSERT_TRUE(planned.x + textWidth("19:15", kWide) + 3 <= expected.x - 2);
    // The box: a row of LEDs above and below the text, two columns either side.
    for (int x = expected.x - 2; x < kWidth - 1; x++) {
        TEST_ASSERT_EQUAL_HEX16(white, f.get(x, 0));
        TEST_ASSERT_EQUAL_HEX16(white, f.get(x, 8));
    }
    TEST_ASSERT_EQUAL_HEX16(navy, f.get(expected.x - 3, 4));
    TEST_ASSERT_EQUAL_HEX16(navy, f.get(kWidth - 1, 4));
    TEST_ASSERT_TRUE(findText(f, "ICE 578", kWide, 0, 9));

    // Past midnight the planned time is yesterday's. It is counted back in
    // seconds and written to the minute, as a timetable would: 00:05:00 less
    // 10:59 is 23:54:01.
    DepartureView night[1] = {depAt("ICE 578", "Leipzig Hbf", 9, 0, 5, "express")};
    night[0].delaySeconds = 10 * 60 + 59;
    renderDepartures(f, s, night, 1, clockAt(23, 56));
    TEST_ASSERT_EQUAL_HEX16(navy, findBoxedTime(f, "00", "05", 0, 9).ink);
    TEST_ASSERT_EQUAL_HEX16(white, findText(f, "23:54", kWide, 0, 9).ink);
    night[0].second = 59;  // 00:05:59 less 10:59 is 23:55:00
    renderDepartures(f, s, night, 1, clockAt(23, 56));
    TEST_ASSERT_EQUAL_HEX16(navy, findBoxedTime(f, "00", "05", 0, 9).ink);
    TEST_ASSERT_EQUAL_HEX16(white, findText(f, "23:55", kWide, 0, 9).ink);
    // The seconds of the expected time are not lost on the way: 12:05:00
    // with 100 seconds of delay was planned for 12:03:20.
    DepartureView odd[1] = {depAt("ICE 578", "Leipzig Hbf", 9, 12, 5, "express")};
    odd[0].delaySeconds = 100;
    renderDepartures(f, s, odd, 1, clockAt(11, 56));
    TEST_ASSERT_EQUAL_HEX16(navy, findBoxedTime(f, "12", "05", 0, 9).ink);
    TEST_ASSERT_EQUAL_HEX16(white, findText(f, "12:03", kWide, 0, 9).ink);

    // A minute late is late: the box is there from sixty seconds on.
    DepartureView minute[1] = {depAt("ICE 578", "Leipzig Hbf", 17, 19, 20, "express")};
    minute[0].delaySeconds = 60;
    renderDepartures(f, s, minute, 1, clockAt(19, 3));
    TEST_ASSERT_EQUAL_HEX16(navy, findBoxedTime(f, "19", "20", 0, 9).ink);
    TEST_ASSERT_EQUAL_HEX16(white, mustFind(f, "19:19", kWide, 0, 9).ink);

    // Under a minute late, or early: no box.
    for (int delay : {59, 0, -45, -600}) {
        DepartureView d[1] = {depAt("ICE 578", "Leipzig Hbf", 17, 19, 20, "express")};
        d[0].delaySeconds = delay;
        renderDepartures(f, s, d, 1, clockAt(19, 3));
        const Found plain = findText(f, "19:20", kWide, 0, 9);
        TEST_ASSERT_TRUE(plain);
        TEST_ASSERT_EQUAL_HEX16(white, plain.ink);
        TEST_ASSERT_EQUAL_HEX16(navy, f.get(plain.x - 2, 0));
    }

    // Cancelled, in both places.
    DepartureView gone[2] = {rows[0], rows[1]};
    gone[0].cancelled = true;
    gone[1].cancelled = true;
    renderDepartures(f, s, gone, 2, clockAt(19, 3));
    TEST_ASSERT_EQUAL_HEX16(navy, findText(f, "fällt aus", kWide, 0, 9).ink);
    TEST_ASSERT_EQUAL_HEX16(pale, findText(f, "fällt aus", kWide, 24, 32).ink);
    TEST_ASSERT_FALSE(findText(f, "19:15", kWide));

    // Clock time not known: minutes, as everywhere else.
    const DepartureView bare[2] = {dep("ICE 578", "Leipzig Hbf", 12, "express"),
                                   dep("RE 1", "Magdeburg", 0, "regional")};
    renderDepartures(f, s, bare, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "12", kWide, 0, 9));
    TEST_ASSERT_TRUE(findText(f, "Min", kWide, 0, 9));
    TEST_ASSERT_TRUE(findText(f, "sofort", kWide, 24, 32));
    const DepartureView later[2] = {dep("ICE 578", "Leipzig Hbf", 12, "express"),
                                    dep("RE 1", "Magdeburg", 30, "regional")};
    renderDepartures(f, s, later, 2, kIdle);
    TEST_ASSERT_EQUAL_INT(1, mustFind(f, "30 Min", kWide, 24, 32).x);
    const DepartureView unknown[2] = {dep("ICE 578", "Leipzig Hbf", -1, "express"),
                                      dep("RE 1", "Magdeburg", -1, "regional")};
    renderDepartures(f, s, unknown, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 0, 9));
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 24, 32));

    // A destination too long for the big letters: bold, then plain, then cut.
    const DepartureView longer[1] = {depAt("RE 1", "Hamburg-Altona", 5, 19, 15)};
    renderDepartures(f, s, longer, 1, clockAt(19, 3));
    TEST_ASSERT_FALSE(findText(f, "Hamburg-Altona", kBig));
    const Found boldDest = findText(f, "Hamburg-Altona", kWideBold, 9, 24);
    TEST_ASSERT_TRUE(boldDest);
    TEST_ASSERT_EQUAL_INT(13, boldDest.y);
    const char* const kLongest = "Frankfurt (Main) Flughafen";
    TEST_ASSERT_TRUE(textWidth(kLongest, kWide) > kWidth - 2);
    const DepartureView longest[1] = {depAt("RE 1", kLongest, 5, 19, 15)};
    renderDepartures(f, s, longest, 1, clockAt(19, 3));
    TEST_ASSERT_FALSE(findText(f, kLongest, kWide, 9, 24));
    Frame plainCut;
    plainCut.fillRect(0, 0, kWidth, kHeight, navy);
    drawTextFitted(plainCut, kLongest, kWidth - 2, 1, 13, white, kWide);
    for (int y = 9; y < 24; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_EQUAL_HEX16(plainCut.get(x, y), f.get(x, y));
}

// S-Bahn Berlin: the next train big, with a big number of minutes and no
// time at all once it is at the platform; the one after it small.
static void test_sbahn_berlin_design() {
    Settings s = settingsFor(Style::SbahnBerlin);
    const Color white = rgb24(0xFFFFFF), blue = rgb24(0x0A0C6E);
    const DepartureView rows[2] = {dep("S41", "Ringbahn", 3, "suburban"),
                                   dep("S8", "Birkenwerder", 12, "suburban")};
    Frame f;
    renderDepartures(f, s, rows, 2, kIdle);
    for (int x = 0; x < kWidth; x++) {
        TEST_ASSERT_TRUE(f.get(x, 18) != blue && f.get(x, 18) != white);
        TEST_ASSERT_EQUAL_HEX16(blue, f.get(x, 17));
        TEST_ASSERT_EQUAL_HEX16(blue, f.get(x, 19));
    }
    // The big number, and "min" small on its baseline.
    const Found unit = findText(f, "min", kWide, 0, 18);
    TEST_ASSERT_TRUE(unit);
    TEST_ASSERT_EQUAL_INT(kWidth - 1, unit.x + textWidth("min", kWide));
    const Found number = findText(f, "3", kBig, 0, 18);
    TEST_ASSERT_TRUE(number);
    // A blank between number and unit, here and below: "3 min", not "3min".
    TEST_ASSERT_EQUAL_INT(unit.x - 3, number.x + textWidth("3", kBig));
    TEST_ASSERT_EQUAL_INT(number.y + 14, unit.y + 7);
    // The destination beside it: bold, because the big letters do not fit
    // next to a number. The line in a box of its colour with rounded ends.
    const Found dest = mustFind(f, "Ringbahn", kWideBold, 0, 18);
    TEST_ASSERT_EQUAL_INT(number.y + 3, dest.y);
    const DepartureView brief[1] = {dep("S3", "Erkner", 3, "suburban")};
    Frame big;
    renderDepartures(big, s, brief, 1, kIdle);
    TEST_ASSERT_EQUAL_INT(number.y, mustFind(big, "Erkner", kBig, 0, 18).y);
    const Found line = findText(f, "S41", kWide, 0, 18);
    TEST_ASSERT_TRUE(line);
    const Color pill = rgb24(lineColor24("suburban", "S41"));
    TEST_ASSERT_EQUAL_HEX16(pill, f.get(line.x - 1, line.y));
    TEST_ASSERT_EQUAL_HEX16(blue, f.get(0, line.y - 2));
    TEST_ASSERT_EQUAL_HEX16(pill, f.get(0, line.y + 3));
    // The train after it.
    const Found nextUnit = findText(f, "min", kWide, 19, 32);
    TEST_ASSERT_TRUE(nextUnit);
    TEST_ASSERT_EQUAL_INT(kWidth - 1, nextUnit.x + textWidth("min", kWide));
    TEST_ASSERT_EQUAL_INT(nextUnit.x - 3,
                          findText(f, "12", kWide, 19, 32).x + textWidth("12", kWide));
    TEST_ASSERT_TRUE(findText(f, "S8", kWide, 19, 32));
    TEST_ASSERT_TRUE(findText(f, "Birkenwerder", kWide, 19, 32));
    // The lines are written in white on their colour, as on the original:
    // also on the lighter ones, such as the ochre of the S46. Black only
    // where white cannot be read, on the yellow of the U4.
    TEST_ASSERT_EQUAL_HEX16(white, line.ink);
    TEST_ASSERT_EQUAL_HEX16(white, mustFind(f, "S8", kWide, 19, 32).ink);
    for (const char* name : {"S46", "S1", "S5", "U1", "U7", "U9"}) {
        const DepartureView both[2] = {dep(name, "Ziel", 3), dep(name, "Ziel", 12)};
        Frame g;
        renderDepartures(g, s, both, 2, kIdle);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(white, mustFind(g, name, kWide, 0, 18).ink, name);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(white, mustFind(g, name, kWide, 19, 32).ink, name);
    }
    TEST_ASSERT_EQUAL_HEX16(rgb24(0xB4802F), rgb24(lineColor24("suburban", "S46")));
    const DepartureView yellow[2] = {dep("U4", "Ziel", 3), dep("U4", "Ziel", 12)};
    Frame u4;
    renderDepartures(u4, s, yellow, 2, kIdle);
    TEST_ASSERT_EQUAL_HEX16(kBlack, mustFind(u4, "U4", kWide, 0, 18).ink);
    TEST_ASSERT_EQUAL_HEX16(kBlack, mustFind(u4, "U4", kWide, 19, 32).ink);

    // At the platform: no time, in neither place, and the destination may
    // use the room.
    const DepartureView here[2] = {dep("S41", "Ringbahn", 0, "suburban"),
                                   dep("S8", "Birkenwerder", 0, "suburban")};
    renderDepartures(f, s, here, 2, kIdle);
    TEST_ASSERT_FALSE(findText(f, "min", kWide));
    TEST_ASSERT_FALSE(findText(f, "0", kBig));
    TEST_ASSERT_FALSE(findText(f, "0", kWide));
    TEST_ASSERT_TRUE(findText(f, "Ringbahn", kBig, 0, 18));
    for (int y = 0; y < kHeight; y++)
        for (int x = 118; x < kWidth; x++) TEST_ASSERT_TRUE(f.get(x, y) == blue || y == 18);
    // The whole row blinks then.
    s.blinkArriving = true;
    Frame off;
    renderDepartures(off, s, here, 2, FrameState{500, false});
    TEST_ASSERT_EQUAL_INT(kWidth, inkPixels(off, Style::SbahnBerlin));  // the rule
    s.blinkArriving = false;

    // Three digits and words: normal size, level with the small destination.
    const DepartureView far[1] = {dep("S41", "Ringbahn", 105, "suburban")};
    renderDepartures(f, s, far, 1, kIdle);
    const Found farNumber = findText(f, "105", kWide, 0, 18);
    const Found farUnit = findText(f, "min", kWide, 0, 18);
    TEST_ASSERT_TRUE(farNumber);
    TEST_ASSERT_TRUE(farUnit);
    TEST_ASSERT_EQUAL_INT(farUnit.y, farNumber.y);
    TEST_ASSERT_EQUAL_INT(farUnit.x - 3, farNumber.x + textWidth("105", kWide));
    DepartureView gone[2] = {dep("S41", "Ringbahn", 3, "suburban"),
                             dep("S8", "Birkenwerder", -1, "suburban")};
    gone[0].cancelled = true;
    renderDepartures(f, s, gone, 2, kIdle);
    TEST_ASSERT_TRUE(findText(f, "fällt aus", kWide, 0, 18));
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 19, 32));

    // A longer destination: bold, then plain, then cut.
    const DepartureView longer[1] = {dep("S8", "Westkreuz", 12, "suburban")};
    renderDepartures(f, s, longer, 1, kIdle);
    TEST_ASSERT_TRUE(findText(f, "Westkreuz", kWideBold, 0, 18));
    const DepartureView thinner[1] = {dep("S8", "Birkenwerder", 12, "suburban")};
    renderDepartures(f, s, thinner, 1, kIdle);
    TEST_ASSERT_FALSE(findText(f, "Birkenwerder", kWideBold, 0, 18));
    TEST_ASSERT_TRUE(findText(f, "Birkenwerder", kWide, 0, 18));
    const DepartureView longest[1] = {dep("S46", "Königs Wusterhausen", 12, "suburban")};
    renderDepartures(f, s, longest, 1, kIdle);
    TEST_ASSERT_FALSE(findText(f, "Königs Wusterhausen", kWide, 0, 18));
    TEST_ASSERT_FALSE(findText(f, "Königs Wusterhausen", kWideBold, 0, 18));
    TEST_ASSERT_TRUE(findText(f, "12", kBig, 0, 18));
}

// London: numbered rows, "1 min" and "5 mins" starting in one column, no
// time for the train that is arriving, a bold clock centred underneath.
static void test_london_design() {
    const Settings s = settingsFor(Style::London);
    const Color amber = rgb24(0xFF9A1E);
    const DepartureView rows[3] = {dep("", "Cockfosters", 0), dep("", "Heathrow T5", 1),
                                   dep("", "Uxbridge", 5)};
    Frame f;
    renderDepartures(f, s, rows, 3, clockAt(19, 3));
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) TEST_ASSERT_TRUE(f.get(x, y) == kBlack || f.get(x, y) == amber);

    // The order numbers end in one column, the destinations follow closely.
    static const char* const kIndex[3] = {"1", "2", "3"};
    static const char* const kDest[3] = {"Cockfosters", "Heathrow T5", "Uxbridge"};
    for (int row = 0; row < 3; row++) {
        const Found index = findText(f, kIndex[row], kWide, row * 8, row * 8 + 7);
        TEST_ASSERT_TRUE(index);
        TEST_ASSERT_EQUAL_INT(5, index.x + textWidth(kIndex[row], kWide));
        const Found dest = findText(f, kDest[row], kWide, row * 8, row * 8 + 7);
        TEST_ASSERT_TRUE(dest);
        TEST_ASSERT_EQUAL_INT(8, dest.x);
    }
    // "min" and "mins" start in one column, the numbers end before it.
    const int unitX = kWidth - textWidth("mins", kWide);
    TEST_ASSERT_EQUAL_INT(unitX, findText(f, "min", kWide, 8, 15).x);
    TEST_ASSERT_EQUAL_INT(unitX, findText(f, "mins", kWide, 16, 23).x);
    TEST_ASSERT_FALSE(findText(f, "mins", kWide, 8, 15));
    TEST_ASSERT_EQUAL_INT(unitX - 4, mustFind(f, "1", kWide, 8, 15).x + textWidth("1", kWide));
    TEST_ASSERT_EQUAL_INT(unitX - 4, mustFind(f, "5", kWide, 16, 23).x + textWidth("5", kWide));
    // The arriving train: no time at all.
    for (int x = 80; x < kWidth; x++)
        for (int y = 0; y < 7; y++) TEST_ASSERT_EQUAL_HEX16(kBlack, f.get(x, y));
    // The clock: bold, centred, no seconds.
    const Found clock = findText(f, "19:03", kWideBold, 24, 32);
    TEST_ASSERT_TRUE(clock);
    TEST_ASSERT_EQUAL_INT(25, clock.y);
    TEST_ASSERT_TRUE(abs(clock.x - (kWidth - clock.x - textWidth("19:03", kWideBold))) <= 1);
    Frame unset;
    renderDepartures(unset, s, rows, 3, kIdle);
    TEST_ASSERT_TRUE(findText(unset, "--:--", kWideBold, 24, 32));
    Frame none;
    renderDepartures(none, s, rows, 0, clockAt(7, 5));
    TEST_ASSERT_TRUE(findText(none, "07:05", kWideBold, 24, 32));

    // A line, where the data has one, stands apart from number and destination.
    DepartureView lines[3] = {dep("U7", "Rudow", 12), dep("M41", "Sonnenallee", 100, "bus"),
                              dep("S41", "Ringbahn", -1, "suburban")};
    lines[1].cancelled = true;
    renderDepartures(f, s, lines, 3, clockAt(19, 3));
    const Found line = findText(f, "U7", kWide, 0, 7);
    TEST_ASSERT_TRUE(line);
    TEST_ASSERT_EQUAL_INT(8, line.x);
    TEST_ASSERT_EQUAL_INT(8 + textWidth("U7", kWide) + 4, findText(f, "Rudow", kWide, 0, 7).x);
    // At a stop of one line it is left out, as on the original.
    const DepartureView same[2] = {dep("Central", "Epping", 2), dep("Central", "Ealing", 4)};
    FrameState oneLine = clockAt(19, 3);
    oneLine.singleLine = true;
    Frame h;
    renderDepartures(h, s, same, 2, oneLine);
    TEST_ASSERT_FALSE(findText(h, "Central", kWide));
    TEST_ASSERT_EQUAL_INT(8, mustFind(h, "Epping", kWide, 0, 7).x);
    TEST_ASSERT_EQUAL_INT(8, mustFind(h, "Ealing", kWide, 8, 15).x);
    renderDepartures(h, s, same, 2, clockAt(19, 3));
    TEST_ASSERT_EQUAL_INT(8, mustFind(h, "Central", kWide, 0, 7).x);
    const Found gone = findText(f, "Cancelled", kWide, 8, 15);
    TEST_ASSERT_TRUE(gone);
    TEST_ASSERT_EQUAL_INT(kWidth, gone.x + textWidth("Cancelled", kWide));
    TEST_ASSERT_TRUE(findText(f, "--", kWide, 16, 23));
    TEST_ASSERT_FALSE(findText(f, "fällt aus", kWide));

    // The numbers are the trains' places among all departures, not the rows
    // of the panel: while the list scrolls, the top row is not the first.
    DepartureView scrolled[3] = {rows[0], rows[1], rows[2]};
    scrolled[0].position = 4;
    scrolled[1].position = 5;
    scrolled[2].position = 1;  // the list has gone round
    renderDepartures(f, s, scrolled, 3, clockAt(19, 3));
    static const char* const kPlace[3] = {"4", "5", "1"};
    for (int row = 0; row < 3; row++) {
        const Found index = mustFind(f, kPlace[row], kWide, row * 8, row * 8 + 7);
        TEST_ASSERT_EQUAL_INT(5, index.x + textWidth(kPlace[row], kWide));
        TEST_ASSERT_EQUAL_INT(8, mustFind(f, kDest[row], kWide, row * 8, row * 8 + 7).x);
    }
    // Two digits: the column widens for all rows of the picture, the
    // numbers still end in one column and nothing is cut off at the edge.
    scrolled[0].position = 9;
    scrolled[1].position = 10;
    scrolled[2].position = 28;
    renderDepartures(f, s, scrolled, 3, clockAt(19, 3));
    static const char* const kLate[3] = {"9", "10", "28"};
    const int indexRight = textWidth("28", kWide);
    for (int row = 0; row < 3; row++) {
        const Found index = mustFind(f, kLate[row], kWide, row * 8, row * 8 + 7);
        TEST_ASSERT_EQUAL_INT(indexRight, index.x + textWidth(kLate[row], kWide));
        TEST_ASSERT_TRUE(index.x >= 0);
        TEST_ASSERT_EQUAL_INT(indexRight + 3,
                              mustFind(f, kDest[row], kWide, row * 8, row * 8 + 7).x);
    }
}

// ===== QR codes and the test picture =====

// What the Python package "qrcode" 8 makes of the same texts (byte mode,
// level L, its own choice of mask); bit x of a row is the module at x.
static void test_qr_code_matches_a_reference() {
    static const uint32_t wifi[] = {
        0x1fd9827f, 0x10401b41, 0x174d4e5d, 0x17530b5d, 0x1758f45d, 0x1047e541,
        0x1fd5557f, 0xb000, 0xaaad7df, 0xddf8391, 0x2b01aed, 0x19414f36,
        0x6a20a43, 0xddef48d, 0x5e3e77c, 0x358309a, 0x1a03504c, 0xb9e07bb,
        0x1239c59, 0x114c4a39, 0x7f308d5, 0x5167300, 0x55ce37f, 0x3183041,
        0xdf3d15d, 0x1ea9035d, 0xdc19d5d, 0xae54b41, 0x4ea0f7f,
    };
    static const uint32_t address[] = {
        0x1fd397f, 0x1046641, 0x174745d, 0x175f05d, 0x1746a5d, 0x1057441,
        0x1fd557f, 0x12d00, 0x104ae5b, 0xf3f326, 0x13ead4a, 0x1f2be98,
        0x1073bcb, 0x98e10f, 0x1e3baeb, 0x1510ea5, 0xdf45d1, 0x91f900,
        0x135087f, 0x915041, 0x13ff55d, 0x1ac415d, 0x1d0565d, 0x1dec741,
        0x125e37f,
    };
    QrCode code;
    TEST_ASSERT_TRUE(makeQrCode("WIFI:T:nopass;S:Abfahrtsmonitor;;", &code));
    TEST_ASSERT_EQUAL_INT(29, code.size);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(wifi, code.rows, 29);
    TEST_ASSERT_TRUE(makeQrCode("http://192.168.4.1/", &code));
    TEST_ASSERT_EQUAL_INT(25, code.size);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(address, code.rows, 25);
}

static void test_qr_code_grows_with_the_text_and_has_a_limit() {
    QrCode code;
    TEST_ASSERT_FALSE(makeQrCode("", &code));
    TEST_ASSERT_FALSE(makeQrCode(nullptr, &code));
    TEST_ASSERT_TRUE(makeQrCode(std::string(17, 'x').c_str(), &code));
    TEST_ASSERT_EQUAL_INT(21, code.size);
    TEST_ASSERT_TRUE(makeQrCode(std::string(18, 'x').c_str(), &code));
    TEST_ASSERT_EQUAL_INT(25, code.size);
    TEST_ASSERT_TRUE(makeQrCode(std::string(33, 'x').c_str(), &code));
    TEST_ASSERT_EQUAL_INT(29, code.size);
    TEST_ASSERT_TRUE(makeQrCode(std::string(kQrMaxTextBytes, 'x').c_str(), &code));
    TEST_ASSERT_EQUAL_INT(29, code.size);
    TEST_ASSERT_FALSE(makeQrCode(std::string(kQrMaxTextBytes + 1, 'x').c_str(), &code));
}

static void test_qr_message_keeps_code_and_text_apart() {
    const char* const lines[] = {"WLAN beitreten:", "Abfahrtsmonitor", "192.168.4.1"};
    QrCode code;
    TEST_ASSERT_TRUE(makeQrCode("WIFI:T:nopass;S:Abfahrtsmonitor;;", &code));
    Frame f;
    drawQrMessage(f, code, lines, 3, 0xF800);
    // Dark modules on a lit ground, every one where it belongs.
    for (int y = 0; y < kHeight; y++) {
        for (int x = 0; x < kHeight; x++) {
            const int cx = x - 1, cy = y - 1;
            const bool dark = cx >= 0 && cy >= 0 && cx < 29 && cy < 29 && code.dark(cx, cy);
            TEST_ASSERT_EQUAL_HEX16(dark ? kBlack : 0xFFFF, f.get(x, y));
        }
    }
    for (int x = kHeight; x < kHeight + 2; x++) TEST_ASSERT_FALSE(columnLit(f, x));
    TEST_ASSERT_TRUE(rightEdge(f) > kHeight + 40);
    TEST_ASSERT_TRUE(rightEdge(f) < kWidth);

    // 18 of the widest letters fit; without a code the text has all the room.
    const char* const wide[] = {"MMMMMMMMMMMMMMMMMM"};
    Frame fits;
    drawQrMessage(fits, code, wide, 1, 0xF800);
    TEST_ASSERT_TRUE(rightEdge(fits) >= kHeight + 85);
    Frame plain, message;
    drawQrMessage(plain, QrCode(), lines, 3, 0xF800);
    drawMessage(message, lines, 3, 0xF800);
    TEST_ASSERT_TRUE(sameFrame(plain, message));
}

static void test_test_pattern_lights_every_led_in_every_colour() {
    Frame f;
    drawTestPattern(f, 0);
    // The frame around each panel is complete, and the two differ.
    TEST_ASSERT_TRUE(f.get(0, 0) != kBlack && f.get(63, 31) != kBlack);
    TEST_ASSERT_TRUE(f.get(64, 0) != kBlack && f.get(127, 31) != kBlack);
    TEST_ASSERT_TRUE(f.get(63, 15) != f.get(64, 15));
    const Color expected[] = {rgb(255, 0, 0), rgb(0, 255, 0), rgb(0, 0, 255), rgb(255, 255, 255)};
    for (int step = 1; step <= 4; step++) {
        drawTestPattern(f, step);
        for (int x = 0; x < kWidth; x++) {
            TEST_ASSERT_EQUAL_HEX16(expected[step - 1], f.get(x, 0));
            TEST_ASSERT_EQUAL_HEX16(expected[step - 1], f.get(x, kHeight - 1));
        }
        TEST_ASSERT_TRUE(litPixels(f) > kWidth * kHeight * 3 / 4);
    }
    drawTestPattern(f, 5);
    TEST_ASSERT_EQUAL_INT(kWidth * kHeight / 2, litPixels(f));
    Frame again;
    drawTestPattern(again, 5 + kTestPatternSteps);
    TEST_ASSERT_TRUE(sameFrame(f, again));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_frame_ignores_out_of_range);
    RUN_TEST(test_frame_fill_rect_is_clipped);
    RUN_TEST(test_colour_conversion);

    RUN_TEST(test_glyphs_ascii_and_umlauts);
    RUN_TEST(test_glyphs_fold_other_accents);
    RUN_TEST(test_glyphs_consume_whole_sequences);
    RUN_TEST(test_glyphs_survive_malformed_utf8);
    RUN_TEST(test_narrow_font_is_fixed_width_except_m_and_w);
    RUN_TEST(test_m_w_and_n_have_all_their_strokes);
    RUN_TEST(test_narrow_font_draws_capitals_and_base_letters);
    RUN_TEST(test_narrow_font_draws_every_umlaut_as_its_base_letter);
    RUN_TEST(test_wide_font_is_proportional_with_lower_case);
    RUN_TEST(test_every_wide_glyph_is_drawn);
    RUN_TEST(test_big_text_is_twice_the_size);
    RUN_TEST(test_measured_width_matches_drawn_width);
    RUN_TEST(test_bold_text_is_one_led_wider_per_glyph);
    RUN_TEST(test_caps_draw_lower_case_as_capitals);
    RUN_TEST(test_fitted_text_that_fits_is_unchanged);
    RUN_TEST(test_fitted_text_is_cut_with_a_dot);
    RUN_TEST(test_fitted_text_never_exceeds_its_width);
    RUN_TEST(test_split_line_between_words);
    RUN_TEST(test_split_line_everything_fits);
    RUN_TEST(test_split_line_inside_a_long_word);
    RUN_TEST(test_split_line_respects_the_buffer);

    RUN_TEST(test_style_ids_round_trip);
    RUN_TEST(test_theme_ids_round_trip);
    RUN_TEST(test_unknown_ids_are_rejected);
    RUN_TEST(test_hex_colours);
    RUN_TEST(test_dark_colours_are_not_usable);
    RUN_TEST(test_theme_colours);
    RUN_TEST(test_rows_per_design);
    RUN_TEST(test_only_the_bvg_designs_use_the_theme);
    RUN_TEST(test_text_and_background_colours);

    RUN_TEST(test_line_colours);
    RUN_TEST(test_matrix_design_uses_line_colours);
    RUN_TEST(test_matrix_design_picks_readable_badge_text);
    RUN_TEST(test_matrix_design_time_states);
    RUN_TEST(test_one_colour_designs_use_one_colour);
    RUN_TEST(test_designs_show_their_number_of_rows);
    RUN_TEST(test_rendering_starts_from_a_clean_frame);
    RUN_TEST(test_destination_never_runs_into_line_or_time);
    RUN_TEST(test_nine_character_line_names_are_drawn_whole);
    RUN_TEST(test_long_line_names_are_cut);
    RUN_TEST(test_platform_design_layout);
    RUN_TEST(test_platform_design_wraps_long_destinations);
    RUN_TEST(test_station_mark_is_dropped_only_when_needed);
    RUN_TEST(test_arriving_row_blinks_when_enabled);
    RUN_TEST(test_cancelled_and_unknown_rows_do_not_blink);
    RUN_TEST(test_stale_mark_blinks_in_the_corner);
    RUN_TEST(test_steady_frame_shows_everything_that_blinks);
    RUN_TEST(test_null_strings_are_empty_strings);
    RUN_TEST(test_designs_survive_hostile_input);
    RUN_TEST(test_designs_stay_readable_on_a_panel_of_32_steps);
    RUN_TEST(test_message_is_centred);
    RUN_TEST(test_message_takes_up_to_three_lines);
    RUN_TEST(test_message_fits_25_characters_and_cuts_longer_lines);
    RUN_TEST(test_message_handles_nothing_to_show);
    RUN_TEST(test_message_colour_follows_the_design);

    RUN_TEST(test_network_destinations_keep_clear_of_line_and_time);
    RUN_TEST(test_network_designs_draw_nine_character_lines_whole);
    RUN_TEST(test_network_lines_keep_clear_of_the_time);
    RUN_TEST(test_network_designs_drop_the_station_mark_when_room_is_short);
    RUN_TEST(test_network_designs_cut_long_line_names);
    RUN_TEST(test_network_designs_keep_the_corner_free);
    RUN_TEST(test_list_designs_keep_their_destination_column);
    RUN_TEST(test_vrr_design);
    RUN_TEST(test_bogestra_design);
    RUN_TEST(test_schwebebahn_design);
    RUN_TEST(test_kvb_design);
    RUN_TEST(test_mvg_design);
    RUN_TEST(test_hochbahn_design);
    RUN_TEST(test_vgf_design);
    RUN_TEST(test_db_design);
    RUN_TEST(test_sbahn_berlin_design);
    RUN_TEST(test_london_design);

    RUN_TEST(test_qr_code_matches_a_reference);
    RUN_TEST(test_qr_code_grows_with_the_text_and_has_a_limit);
    RUN_TEST(test_qr_message_keeps_code_and_text_apart);
    RUN_TEST(test_test_pattern_lights_every_led_in_every_colour);
    return UNITY_END();
}
