#pragma once
// QR codes small enough for a panel 32 LEDs high — pure, unit tested on the
// host. Written here rather than taken from a library because so little of
// the standard is needed: byte mode, the lowest error correction, and the
// three smallest sizes, which all have a single block of data.

#include <stddef.h>
#include <stdint.h>

namespace display {

constexpr int kQrMaxSize = 29;            // modules per side of a version 3 code
constexpr size_t kQrMaxTextBytes = 53;    // what a version 3 code holds

struct QrCode {
    int size = 0;                 // 21, 25 or 29; 0: no code
    uint32_t rows[kQrMaxSize]{};  // bit x of row y: is this module dark?
    bool dark(int x, int y) const { return (rows[y] >> x) & 1; }
};

// The smallest code that holds `text`. False if it is empty or too long.
bool makeQrCode(const char* text, QrCode* out);

}  // namespace display
