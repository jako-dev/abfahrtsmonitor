// Renders the display designs to image files on the host, with the same code
// that draws on the LED matrix. Used for the pictures in the README and to
// look at a layout change without flashing a device.
//
// Build and run through tools/preview/render.py.

#include <stdio.h>
#include <string.h>

#include <string>

#include "display.h"

using namespace display;

static const DepartureView kBerlin[] = {
    {"U7", "S+U Rathaus Spandau", "subway", 0, 0, false},
    {"M41", "Sonnenallee/Baumschulenstr.", "bus", 3, 180, false},
    {"U8", "S+U Wittenau", "subway", 7, 0, false},
};

static const DepartureView kMixed[] = {
    {"S41", "Ringbahn", "suburban", 2, 0, false},
    {"U4", "Innsbrucker Platz", "subway", 12, 0, false},
    {"RE1", "Frankfurt (Oder)", "regional", 24, 0, true},
};

static const DepartureView kLong[] = {
    {"S46", "S Königs Wusterhausen", "suburban", 14, 0, false},
    {"N7", "Flughafen BER", "bus", 28, 0, false},
    {"ICE 578", "Hamburg-Altona", "express", 95, 0, false},
};

static bool writePpm(const std::string& path, const Frame& frame) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
    for (int y = 0; y < kHeight; y++) {
        for (int x = 0; x < kWidth; x++) {
            const Color c = frame.get(x, y);
            // RGB565 back to 8 bits per channel, the way the panel driver does
            const unsigned char rgb8[3] = {
                (unsigned char)(((c >> 11) & 0x1F) * 255 / 31),
                (unsigned char)(((c >> 5) & 0x3F) * 255 / 63),
                (unsigned char)((c & 0x1F) * 255 / 31),
            };
            fwrite(rgb8, 1, 3, f);
        }
    }
    return fclose(f) == 0;
}

static int g_failed = 0;

static void save(const std::string& dir, const char* name, const Frame& frame) {
    const std::string path = dir + "/" + name + ".ppm";
    if (!writePpm(path, frame)) {
        fprintf(stderr, "cannot write %s\n", path.c_str());
        g_failed++;
    }
}

template <size_t N>
static void departures(const std::string& dir, const char* name, Settings settings,
                       const DepartureView (&rows)[N], bool stale = false) {
    Frame frame;
    FrameState state = {0, stale};
    renderDepartures(frame, settings, rows, (int)N, state);
    save(dir, name, frame);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";

    Settings matrix;
    Settings platform;
    platform.style = Style::BvgPlatform;
    Settings compact;
    compact.style = Style::BvgCompact;

    departures(dir, "led_matrix", matrix, kBerlin);
    departures(dir, "led_matrix_mixed", matrix, kMixed, true);
    departures(dir, "led_matrix_long", matrix, kLong);

    departures(dir, "bvg_platform", platform, kBerlin);
    departures(dir, "bvg_platform_mixed", platform, kMixed, true);
    departures(dir, "bvg_platform_long", platform, kLong);

    departures(dir, "bvg_compact", compact, kBerlin);
    departures(dir, "bvg_compact_mixed", compact, kMixed, true);
    departures(dir, "bvg_compact_long", compact, kLong);

    Settings white = platform;
    white.theme = Theme::BvgWhite;
    departures(dir, "bvg_platform_white", white, kBerlin);
    Settings amber = platform;
    amber.theme = Theme::Amber;
    departures(dir, "bvg_platform_amber", amber, kBerlin);
    Settings red = platform;
    red.theme = Theme::Red;
    departures(dir, "bvg_platform_red", red, kBerlin);
    Settings green = platform;
    green.theme = Theme::Green;
    departures(dir, "bvg_platform_green", green, kBerlin);
    Settings custom = compact;
    custom.theme = Theme::Custom;
    custom.customColor = 0x40E0FF;
    departures(dir, "bvg_compact_custom", custom, kBerlin);

    {
        Frame frame;
        const char* lines[] = {"Keine Daten", "Quelle nicht erreichbar"};
        drawMessage(frame, lines, 2, messageColor(platform));
        save(dir, "message", frame);
    }

    return g_failed ? 1 : 0;
}
