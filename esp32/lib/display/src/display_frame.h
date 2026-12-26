#pragma once
// The picture that goes on the LED matrix — pure, no Arduino or driver
// dependency, so everything that draws is unit tested on the host (see
// test/test_display) and can be rendered to an image (tools/preview).
//
// The designs draw into a Frame; the firmware then copies the pixels that
// changed to the panel (and all of them every few seconds). Drawing straight
// to the panel meant clearing it and redrawing it twenty times a second,
// which shows as flicker.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace display {

// Two chained 64x32 HUB75 panels. The layouts in display_render.cpp are made
// for exactly this size.
constexpr int kWidth = 128;
constexpr int kHeight = 32;

// RGB565, the format the HUB75 driver's drawPixel() takes.
typedef uint16_t Color;

constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (Color)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// From 0xRRGGBB.
constexpr Color rgb24(uint32_t c) {
    return rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
}

constexpr Color kBlack = 0;

class Frame {
public:
    Frame() { clear(); }

    void clear() { memset(px_, 0, sizeof(px_)); }

    // Out-of-range coordinates are ignored, so a layout can never write
    // outside the buffer whatever text it is given.
    void set(int x, int y, Color c) {
        if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return;
        px_[y * kWidth + x] = c;
    }

    Color get(int x, int y) const {
        if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return kBlack;
        return px_[y * kWidth + x];
    }

    void fillRect(int x, int y, int w, int h, Color c) {
        for (int yy = y; yy < y + h; yy++) {
            for (int xx = x; xx < x + w; xx++) set(xx, yy, c);
        }
    }

    // Row-major pixels, kWidth * kHeight of them.
    const Color* data() const { return px_; }
    static constexpr size_t kBytes = sizeof(Color) * kWidth * kHeight;

private:
    Color px_[kWidth * kHeight];
};

}  // namespace display
