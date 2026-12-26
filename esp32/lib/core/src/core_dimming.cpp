#include "core_dimming.h"

namespace core {

// CIE 1931: how much light (0..1) it takes for a lightness of 0..1.
static float lightFor(float lightness) {
    const float L = lightness * 100.0f;
    if (L <= 8.0f) return L / 902.3f;
    const float t = (L + 16.0f) / 116.0f;
    return t * t * t;
}

void dimmingTable(uint8_t brightness, uint16_t table[kDimmingLevels]) {
    const int top = (int)kDimmingLevels - 1;
    if (brightness != 0 && brightness < kDimmingMinBrightness) brightness = kDimmingMinBrightness;
    const float scale = (float)brightness / 255.0f;
    for (int level = 0; level <= top; level++) {
        if (level == 0 || brightness == 0) {
            table[level] = 0;
            continue;
        }
        const float steps = lightFor((float)level / (float)top) * scale * (float)top;
        long fine = (long)(steps * (float)kDimmingStep + 0.5f);
        // Never 0 for a level that is lit: dimColor() tells "dark" from "off" by it.
        if (fine < 1) fine = 1;
        if (fine > (long)top * kDimmingStep) fine = (long)top * kDimmingStep;
        table[level] = (uint16_t)fine;
    }
}

uint16_t dimColor(uint16_t rgb565, const uint16_t table[kDimmingLevels]) {
    // Green by the upper five of its six bits.
    const uint16_t red = table[(rgb565 >> 11) & 0x1F];
    const uint16_t green = table[(rgb565 >> 6) & 0x1F];
    const uint16_t blue = table[rgb565 & 0x1F];
    uint16_t strongest = red > green ? red : green;
    if (blue > strongest) strongest = blue;

    const uint16_t half = kDimmingStep / 2;
    uint8_t r, g, b;
    if (strongest >= half) {
        r = (uint8_t)((red + half) / kDimmingStep);
        g = (uint8_t)((green + half) / kDimmingStep);
        b = (uint8_t)((blue + half) / kDimmingStep);
    } else {
        // Too dark for one step (or black, where nothing is lit).
        r = (red != 0 && 2 * red >= strongest) ? 1 : 0;
        g = (green != 0 && 2 * green >= strongest) ? 1 : 0;
        b = (blue != 0 && 2 * blue >= strongest) ? 1 : 0;
    }
    // Green back into its six-bit field: the step in the upper five bits,
    // which are the ones a driver with five bits per channel shows. The
    // lowest bit repeats the top one, as RGB565 widens five bits to six.
    const uint8_t g6 = (uint8_t)((g << 1) | (g >> 4));
    return (uint16_t)((r << 11) | (g6 << 5) | b);
}

}  // namespace core
