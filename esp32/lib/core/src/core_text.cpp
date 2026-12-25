#include "core_text.h"

namespace core {

namespace {

// U+00C0..U+017F (Latin-1 letters and Latin Extended-A), one character per
// code point: the letter without its diacritic. Ligatures and letters with no
// decomposition take their nearest look-alike (Æ -> A, Ø -> O, Þ -> T, ß -> s,
// Œ -> O, ı -> i); U+00D7 and U+00F7 are the multiplication and division signs.
const char LATIN_FOLD[] =
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs"   // U+00C0
    "aaaaaaaceeeeiiiidnooooo/ouuuuyty"   // U+00E0
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGg"   // U+0100
    "GgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"   // U+0120
    "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSs"   // U+0140
    "SsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";  // U+0160

}  // namespace

char foldToAscii(uint32_t codepoint) {
    if (codepoint < 0x80) return (char)codepoint;
    if (codepoint >= 0x00C0 && codepoint <= 0x017F) return LATIN_FOLD[codepoint - 0x00C0];

    switch (codepoint) {
        case 0x00A0: return ' ';              // no-break space
        case 0x00AB: case 0x00BB: return '"'; // guillemets
        case 0x00B4: return '\'';             // acute accent used as apostrophe
        case 0x0218: return 'S';              // Romanian S/T with comma below
        case 0x0219: return 's';
        case 0x021A: return 'T';
        case 0x021B: return 't';
        case 0x1E9E: return 'S';              // capital sharp s
        case 0x2010: case 0x2011: case 0x2012:
        case 0x2013: case 0x2014: case 0x2015: return '-';  // hyphens and dashes
        case 0x2018: case 0x2019: case 0x201A: case 0x2032: return '\'';
        case 0x201C: case 0x201D: case 0x201E: return '"';
        default: return '?';
    }
}

}  // namespace core
