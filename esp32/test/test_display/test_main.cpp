// Host-side unit tests for the drawing code in lib/display.
// Run with:  pio test -e native
#include <string.h>

#include <iterator>
#include <string>
#include <vector>

#include <unity.h>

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

static const Style kAllStyles[] = {Style::LedMatrix, Style::BvgPlatform, Style::BvgCompact};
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

static void test_narrow_font_is_fixed_width() {
    TEST_ASSERT_EQUAL_INT(0, textWidth("", kNarrow));
    TEST_ASSERT_EQUAL_INT(4, textWidth("A", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("ABC", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("i.l", kNarrow));
    TEST_ASSERT_EQUAL_INT(14, textWidth("Äöß", kNarrow));
    // 25 characters fit across the display
    TEST_ASSERT_EQUAL_INT(124, textWidth("1234567890123456789012345", kNarrow));
    TEST_ASSERT_EQUAL_INT(7, textHeight(kNarrow));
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
    static const TextStyle kStyles[] = {kNarrow, kWide, kBig};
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
    // The firmware sizes its row buffer with kMaxRows.
    for (Style style : kAllStyles) {
        TEST_ASSERT_TRUE(rowsFor(style) >= 1 && rowsFor(style) <= kMaxRows);
    }
    TEST_ASSERT_FALSE(isMonochrome(Style::LedMatrix));
    TEST_ASSERT_TRUE(isMonochrome(Style::BvgPlatform));
    TEST_ASSERT_TRUE(isMonochrome(Style::BvgCompact));
}

// ===== designs =====

// Time zero (everything that blinks is lit), fresh data.
static const FrameState kIdle = {0, false};

static void test_line_colours() {
    TEST_ASSERT_EQUAL_HEX32(0x528DBA, lineColor24("subway", "U7"));
    TEST_ASSERT_EQUAL_HEX32(0x528DBA, lineColor24("subway", "u7"));
    TEST_ASSERT_EQUAL_HEX32(0xA23B1E, lineColor24("suburban", "S41"));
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

        renderDepartures(none, s, rows, 0, kIdle);
        TEST_ASSERT_EQUAL_INT(0, litPixels(none));
        renderDepartures(null, s, nullptr, 3, kIdle);
        TEST_ASSERT_EQUAL_INT(0, litPixels(null));

        // One row fewer lights fewer LEDs: the last row really is drawn.
        Frame fewer;
        renderDepartures(fewer, s, rows, rowsFor(style) - 1, kIdle);
        TEST_ASSERT_TRUE(litPixels(fewer) < litPixels(exact));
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

    // Besides the fixed texts one destination of every width from 13 to 120
    // columns, so that every line and time meets one that just fits on a
    // single line and one that just does not. In the wide font "W" takes 5
    // columns, "'" 2 and "!" 1, each followed by one dark column.
    std::vector<std::string> directions(std::begin(kDirections), std::end(kDirections));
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

    for (Style style : kAllStyles) {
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
                        const int gap = isMonochrome(style) ? 3 : 2;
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
    for (Style style : kAllStyles) {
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
    for (Style style : kAllStyles) {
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
        TEST_ASSERT_TRUE_MESSAGE(sameFrame(steadyOn, steadyOff), "no blinking unless enabled");

        s.blinkArriving = true;
        Frame blinkOn, blinkOff, blinkOnAgain;
        renderDepartures(blinkOn, s, rows, 2, on);
        renderDepartures(blinkOff, s, rows, 2, off);
        renderDepartures(blinkOnAgain, s, rows, 2, onAgain);
        TEST_ASSERT_TRUE(sameFrame(blinkOn, steadyOn));
        TEST_ASSERT_TRUE(sameFrame(blinkOnAgain, steadyOn));
        TEST_ASSERT_TRUE(litPixels(blinkOff) < litPixels(blinkOn));
        TEST_ASSERT_TRUE(litPixels(blinkOff) > 0);  // the other row stays

        // Dark phase: only the first row is missing. Its place stays empty,
        // the second row does not move up.
        for (int y = 0; y < kHeight; y++) {
            for (int x = 0; x < kWidth; x++) {
                if (blinkOff.get(x, y) != kBlack) {
                    TEST_ASSERT_EQUAL_HEX16(blinkOn.get(x, y), blinkOff.get(x, y));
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
            TEST_ASSERT_TRUE(sameFrame(a, b));
        }
    }
}

static void test_stale_mark_blinks_in_the_corner() {
    // The last row once as an ordinary departure and once cancelled: the
    // "fällt aus" of the platform design ends closest to the corner.
    for (int cancelledLast = 0; cancelledLast < 2; cancelledLast++) {
        for (Style style : kAllStyles) {
            DepartureView rows[3] = {dep("U7", "Rudow", 3), dep("U8", "Wittenau", 12),
                                     dep("U9", "Osloer Str.", 15)};
            rows[rowsFor(style) - 1].cancelled = cancelledLast != 0;
            const Settings s = settingsFor(style);
            Frame fresh, staleOn, staleOff;
            renderDepartures(fresh, s, rows, 3, FrameState{0, false});
            renderDepartures(staleOn, s, rows, 3, FrameState{0, true});
            renderDepartures(staleOff, s, rows, 3, FrameState{500, true});
            TEST_ASSERT_TRUE(sameFrame(fresh, staleOff));
            TEST_ASSERT_FALSE(sameFrame(fresh, staleOn));
            // The mark sits where no design draws anything else, with a dark
            // column between it and the nearest text...
            for (int y = kHeight - 2; y < kHeight; y++) {
                for (int x = kWidth - 3; x < kWidth; x++) {
                    TEST_ASSERT_EQUAL_HEX16_MESSAGE(kBlack, fresh.get(x, y), styleId(style));
                }
                for (int x = kWidth - 2; x < kWidth; x++) {
                    TEST_ASSERT_TRUE(staleOn.get(x, y) != kBlack);
                }
            }
            // ...and is the only difference.
            TEST_ASSERT_EQUAL_INT(litPixels(fresh) + 4, litPixels(staleOn));
            const Color expected = isMonochrome(style) ? rgb24(ledColor24(s)) : rgb(255, 0, 0);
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
                const DepartureView rows[3] = {dep(a, b, 0), dep(b, a, 5), dep(a, huge.c_str(), 150)};
                Frame f;
                renderDepartures(f, s, rows, 3, FrameState{0, true});
            }
        }
        const DepartureView big[3] = {dep(huge.c_str(), huge.c_str(), 1),
                                      dep(huge.c_str(), "", 22), dep("", huge.c_str(), 333)};
        Frame f;
        renderDepartures(f, s, big, 3, kIdle);
        TEST_ASSERT_TRUE(litPixels(f) > 0);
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
    RUN_TEST(test_narrow_font_is_fixed_width);
    RUN_TEST(test_narrow_font_draws_capitals_and_base_letters);
    RUN_TEST(test_narrow_font_draws_every_umlaut_as_its_base_letter);
    RUN_TEST(test_wide_font_is_proportional_with_lower_case);
    RUN_TEST(test_every_wide_glyph_is_drawn);
    RUN_TEST(test_big_text_is_twice_the_size);
    RUN_TEST(test_measured_width_matches_drawn_width);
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
    RUN_TEST(test_message_is_centred);
    RUN_TEST(test_message_takes_up_to_three_lines);
    RUN_TEST(test_message_fits_25_characters_and_cuts_longer_lines);
    RUN_TEST(test_message_handles_nothing_to_show);
    RUN_TEST(test_message_colour_follows_the_design);
    return UNITY_END();
}
