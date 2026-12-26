#pragma once
// Text helpers for a display that only has ASCII glyphs — pure, unit tested
// on the host.

#include <stdint.h>

namespace core {

// The ASCII character a Unicode code point is drawn as on the panel.
//
// The fonts in lib/display have ASCII glyphs. (The German umlauts and the
// sharp s it picks out itself before asking here: its wide font has glyphs
// for them, its narrow font a table of base letters.) Station names come from
// all over Europe, so every accented Latin letter is folded to its base
// letter (ä -> a, ø -> o, č -> c, ł -> l, ß -> s) and typographic dashes and
// quotes to their plain forms: "KOBENHAVN" reads, "K?BENHAVN" does not.
// Returns '?' for anything without a sensible stand-in (other scripts, emoji).
char foldToAscii(uint32_t codepoint);

}  // namespace core
