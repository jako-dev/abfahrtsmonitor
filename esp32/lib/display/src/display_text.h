#pragma once
// Text on the matrix: two 7 LED high pixel fonts.

#include "display_frame.h"

namespace display {

constexpr int kGlyphHeight = 7;

enum class Font : uint8_t {
    // 4x7, capitals only: 25 characters fit across the display. Every
    // character has the same width, except that "M" and "W" are 5 LEDs wide,
    // which their three strokes need. Lower case is drawn with the capital
    // glyphs and accented letters without their accent.
    Narrow = 0,
    // The classic 5x7 dot matrix font with lower case and German umlauts.
    // Each character takes only the width it needs.
    Wide,
};

struct TextStyle {
    Font font;
    // 1 draws the glyphs as they are, 2 doubles them (14 LEDs high) with
    // smoothed diagonals. Other values are treated as 1.
    uint8_t scale;
    // Every stroke one LED wider, and each glyph with it ("M" and "W"
    // three, so that their strokes stay apart): the double-stroke letters
    // many real displays use for the line or the destination.
    bool bold;
    // Lower case letters are drawn as capitals ("ß" stays as it is).
    bool caps;
};

constexpr TextStyle kNarrow = {Font::Narrow, 1, false, false};
constexpr TextStyle kWide = {Font::Wide, 1, false, false};
constexpr TextStyle kBig = {Font::Wide, 2, false, false};
constexpr TextStyle kWideBold = {Font::Wide, 1, true, false};
constexpr TextStyle kWideCaps = {Font::Wide, 1, false, true};
constexpr TextStyle kWideBoldCaps = {Font::Wide, 1, true, true};

// One character as the fonts know it: ASCII, or one of the codes below for
// the letters that the wide font draws with their dots.
typedef uint8_t Glyph;
constexpr Glyph kGlyphAe = 0x80;       // Ä
constexpr Glyph kGlyphOe = 0x81;       // Ö
constexpr Glyph kGlyphUe = 0x82;       // Ü
constexpr Glyph kGlyphAeSmall = 0x83;  // ä
constexpr Glyph kGlyphOeSmall = 0x84;  // ö
constexpr Glyph kGlyphUeSmall = 0x85;  // ü
constexpr Glyph kGlyphEszett = 0x86;   // ß

// Decodes one UTF-8 code point. Station names arrive as UTF-8 and the fonts
// are ASCII plus the German umlauts, so any other accented Latin letter is
// folded to its base letter ("é" becomes "e") and anything the fonts cannot
// show becomes "?". Advances `p` past the whole sequence; never reads past
// the terminating NUL, also not for a truncated or malformed sequence.
Glyph nextGlyph(const char*& p);

// Number of glyphs (not bytes) a UTF-8 string draws.
int glyphCount(const char* text);

// Height of a line of text in LEDs.
int textHeight(TextStyle style);

// Width of a UTF-8 string in LEDs, without a trailing gap.
int textWidth(const char* text, TextStyle style = kNarrow);

// Draws a UTF-8 string with its top left corner at (x, y) and returns the
// width it took, which is always textWidth() of the same string. Characters
// without a glyph leave a blank cell.
int drawText(Frame& frame, const char* text, int x, int y, Color color, TextStyle style = kNarrow);

// Like drawText(), but never wider than `maxWidth`. A text that is too long
// is cut and ends in "." to show it was cut, on a glyph boundary so a
// multi-byte character is never split in half. Returns the width drawn.
int drawTextFitted(Frame& frame, const char* text, int maxWidth, int x, int y, Color color,
                   TextStyle style = kNarrow);

// Splits a text that is wider than `maxWidth` into two lines. Breaks at the
// last space, or after the last "-" or "/", that keeps the first line within
// the width, and in the middle of a word only when there is no such place.
//
// `first` receives the first line (NUL-terminated, at most `firstSize` bytes
// including the NUL); the return value points at the rest inside `text`, or
// at its terminating NUL when everything fitted into the first line.
const char* splitLine(const char* text, int maxWidth, TextStyle style, char* first,
                      size_t firstSize);

}  // namespace display
