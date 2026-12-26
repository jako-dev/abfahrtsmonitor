#include "core_dimming.h"

namespace core {

// CIE 1931: how much light (0..1) it takes for a lightness of 0..1.
static float lightFor(float lightness) {
    const float L = lightness * 100.0f;
    if (L <= 8.0f) return L / 902.3f;
    const float t = (L + 16.0f) / 116.0f;
    return t * t * t;
}

void dimmingTable(uint8_t brightness, Dimming& dimming) {
    const int top = (int)kDimmingLevels - 1;
    if (brightness != 0 && brightness < kDimmingMinBrightness) brightness = kDimmingMinBrightness;
    const float scale = (float)brightness / 255.0f;
    for (int level = 0; level <= top; level++) {
        const float light = lightFor((float)level / (float)top);
        dimming.light[level] = (uint16_t)(light * 65535.0f + 0.5f);

        long steps = 0;
        if (level != 0 && brightness != 0) {
            steps = (long)(light * scale * (float)top * (float)kDimmingStep + 0.5f);
            // Never 0 for a level that is lit: dimColor() tells "dark" from
            // "off" by it.
            if (steps < 1) steps = 1;
            if (steps > (long)top * kDimmingStep) steps = (long)top * kDimmingStep;
        }
        dimming.steps[level] = (uint16_t)steps;
    }
}

uint16_t dimColor(uint16_t rgb565, const Dimming& dimming) {
    // Green by the upper five of its six bits.
    const unsigned red = (rgb565 >> 11) & 0x1F;
    const unsigned green = (rgb565 >> 6) & 0x1F;
    const unsigned blue = rgb565 & 0x1F;
    unsigned strongest = red > green ? red : green;
    if (blue > strongest) strongest = blue;

    uint8_t r, g, b;
    if (dimming.steps[strongest] >= kDimmingStep) {
        const unsigned half = kDimmingStep / 2;
        r = (uint8_t)((dimming.steps[red] + half) / kDimmingStep);
        g = (uint8_t)((dimming.steps[green] + half) / kDimmingStep);
        b = (uint8_t)((dimming.steps[blue] + half) / kDimmingStep);
    } else if (dimming.steps[strongest] != 0) {
        // Darker than one step: the colour as it would be with its strongest
        // channel at exactly one step. That is decided by the light of the
        // levels, not by the brightness, and at one step both rules say the
        // same: a channel never goes out again while the brightness is
        // turned up.
        const uint32_t most = dimming.light[strongest];
        r = (2u * dimming.light[red] >= most) ? 1 : 0;
        g = (2u * dimming.light[green] >= most) ? 1 : 0;
        b = (2u * dimming.light[blue] >= most) ? 1 : 0;
    } else {
        r = g = b = 0;  // black, or the panel is off
    }
    // Green back into its six-bit field: the step in the upper five bits,
    // which are the ones a driver with five bits per channel shows. The
    // lowest bit repeats the top one, as RGB565 widens five bits to six.
    const uint8_t g6 = (uint8_t)((g << 1) | (g >> 4));
    return (uint16_t)((r << 11) | (g6 << 5) | b);
}

}  // namespace core
