#include "core_dimming.h"

namespace core {

// CIE 1931: how much light (0..1) it takes for a lightness of 0..1.
static float lightFor(float lightness) {
    const float L = lightness * 100.0f;
    if (L <= 8.0f) return L / 902.3f;
    const float t = (L + 16.0f) / 116.0f;
    return t * t * t;
}

void dimmingTable(uint8_t brightness, uint8_t table[kDimmingLevels]) {
    const int top = (int)kDimmingLevels - 1;
    const float scale = (float)brightness / 255.0f;
    for (int level = 0; level <= top; level++) {
        if (level == 0 || brightness == 0) {
            table[level] = 0;
            continue;
        }
        const float light = lightFor((float)level / (float)top) * scale;
        int out = (int)(light * (float)top + 0.5f);
        if (out < 1) out = 1;
        if (out > top) out = top;
        table[level] = (uint8_t)out;
    }
}

uint16_t dimColor(uint16_t rgb565, const uint8_t table[kDimmingLevels]) {
    const uint8_t red = (uint8_t)((rgb565 >> 11) & 0x1F);
    const uint8_t green6 = (uint8_t)((rgb565 >> 5) & 0x3F);
    const uint8_t blue = (uint8_t)(rgb565 & 0x1F);
    // Green by its upper five bits; its faintest shade must not round to off.
    uint8_t green = (uint8_t)(green6 >> 1);
    if (green6 != 0 && green == 0) green = 1;

    const uint8_t r = table[red];
    const uint8_t g = table[green];
    const uint8_t b = table[blue];
    // Back to six bits the way the driver widens red and blue: the top bit
    // repeated at the bottom. All three channels then light up alike.
    const uint8_t g6 = (uint8_t)((g << 1) | (g >> 4));
    return (uint16_t)((r << 11) | (g6 << 5) | b);
}

}  // namespace core
