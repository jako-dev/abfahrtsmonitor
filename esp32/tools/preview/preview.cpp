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

// The last three values are the clock time, for the design that shows one:
// it is 19:03 in these pictures (previewClock()).
static const DepartureView kBerlin[] = {
    {"U7", "S+U Rathaus Spandau", "subway", 0, 0, false, true, 19, 3},
    {"M41", "Sonnenallee/Baumschulenstr.", "bus", 3, 180, false, true, 19, 6},
    {"U8", "S+U Wittenau", "subway", 7, 0, false, true, 19, 10},
};

static const DepartureView kMixed[] = {
    {"S41", "Ringbahn", "suburban", 2, 0, false, true, 19, 5},
    {"U4", "Innsbrucker Platz", "subway", 12, 0, false, true, 19, 15},
    {"RE1", "Frankfurt (Oder)", "regional", 24, 0, true, true, 19, 27},
};

static const DepartureView kLong[] = {
    {"S46", "S Königs Wusterhausen", "suburban", 14, 0, false, true, 19, 17},
    {"N7", "Flughafen BER", "bus", 28, 0, false, true, 19, 31},
    {"ICE 578", "Hamburg-Altona", "express", 95, 0, false, true, 20, 38},
};

// What the designs modelled on other networks' displays show in the README:
// departures as they could stand on the original.
static const DepartureView kDuesseldorf[] = {
    {"706", "Hamm", "tram", 0, 0, false},
    {"708", "Heinrichstr.", "tram", 6, 0, false},
    {"709", "Gerresheim", "tram", 7, 0, false},
    {"U79", "Duisburg", "subway", 12, 0, false},
};

static const DepartureView kBochum[] = {
    {"U35", "Herne", "subway", 3, 0, false},
    {"308", "Gerthe", "tram", 8, 0, false},
    {"318", "Dahlhausen", "tram", 18, 0, false},
};

static const DepartureView kWuppertal[] = {
    {"60", "Vohwinkel", "suburban", 3, 0, false},
    {"60", "Oberbarmen", "suburban", 7, 0, false},
};

static const DepartureView kKoeln[] = {
    {"1", "Bensberg", "tram", 0, 0, false},
    {"9", "S\xC3\xBClz", "tram", 5, 0, false},
    {"7", "Z\xC3\xBCndorf", "tram", 11, 0, false},
};

static const DepartureView kMuenchen[] = {
    {"U5", "Neuperlach S\xC3\xBC""d", "subway", 4, 0, false},
    {"U3", "Moosach", "subway", 9, 0, false},
};

static const DepartureView kHamburg[] = {
    {"U3", "Schlump", "subway", 0, 0, false},
    {"U3", "Barmbek", "subway", 5, 0, false},
};

static const DepartureView kFrankfurt[] = {
    {"U5", "Hauptbahnhof", "subway", 2, 0, false},
    {"U4", "Bockenheimer Warte", "subway", 8, 0, false},
};

// Due at 19:18 instead of 19:13, and at 19:33.
static const DepartureView kBahn[] = {
    {"RE 2", "Cottbus", "regional", 15, 300, false, true, 19, 18},
    {"RB 14", "Nauen", "regional", 30, 0, false, true, 19, 33},
};

static const DepartureView kSbahn[] = {
    {"S5", "Westkreuz", "suburban", 1, 0, false},
    {"S7", "Potsdam Hbf", "suburban", 2, 0, false},
};

static const DepartureView kLondonRows[] = {
    {"Central", "Newbury Park", "subway", 0, 0, false},
    {"Central", "Epping", "subway", 1, 0, false},
    {"Central", "Woodford", "subway", 5, 0, false},
};

// Saturday, 26.12.2026, 19:03
static WallClock previewClock() {
    WallClock clock;
    clock.valid = true;
    clock.hour = 19;
    clock.minute = 3;
    clock.weekday = 6;
    clock.day = 26;
    clock.month = 12;
    clock.year = 2026;
    return clock;
}

// What a design does with the unusual: the next vehicle cancelled, more
// than 99 minutes, a time that is not known.
static const DepartureView kEdges[] = {
    {"U7", "S+U Rathaus Spandau", "subway", 4, 0, true, true, 19, 7},
    {"M41", "Sonnenallee/Baumschulenstr.", "bus", 105, 0, false, true, 20, 48},
    {"U8", "S+U Wittenau", "subway", -1, 0, false, false, 0, 0},
    {"S42", "Ringbahn", "suburban", 0, 0, false, true, 19, 3},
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
    FrameState state;
    state.stale = stale;
    state.clock = previewClock();
    // As the firmware does: a stop where every departure is of one line.
    state.singleLine = true;
    for (size_t i = 1; i < N; i++) {
        if (strcmp(rows[i].line, rows[0].line) != 0) state.singleLine = false;
    }
    renderDepartures(frame, settings, rows, (int)N, state);
    save(dir, name, frame);
}

// One of the designs modelled on another network: with departures of its
// home, and with the three lists every design is looked at with.
template <size_t N>
static void network(const std::string& dir, Style style, const DepartureView (&home)[N]) {
    Settings settings;
    settings.style = style;
    const std::string id = styleId(style);
    departures(dir, id.c_str(), settings, home);
    departures(dir, (id + "_berlin").c_str(), settings, kBerlin);
    departures(dir, (id + "_mixed").c_str(), settings, kMixed, true);
    departures(dir, (id + "_long").c_str(), settings, kLong);
    departures(dir, (id + "_edges").c_str(), settings, kEdges);
    // Without the time, with one departure, with none.
    {
        Frame frame;
        FrameState state;
        renderDepartures(frame, settings, kEdges + 1, 1, state);
        save(dir, (id + "_one_noclock").c_str(), frame);
    }
    {
        Frame frame;
        FrameState state;
        state.clock = previewClock();
        renderDepartures(frame, settings, nullptr, 0, state);
        save(dir, (id + "_empty").c_str(), frame);
    }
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

    network(dir, Style::Vrr, kDuesseldorf);
    network(dir, Style::Bogestra, kBochum);
    network(dir, Style::Schwebebahn, kWuppertal);
    network(dir, Style::Kvb, kKoeln);
    network(dir, Style::Mvg, kMuenchen);
    network(dir, Style::Hochbahn, kHamburg);
    network(dir, Style::Vgf, kFrankfurt);
    network(dir, Style::Db, kBahn);
    network(dir, Style::SbahnBerlin, kSbahn);
    network(dir, Style::London, kLondonRows);
    {
        // London while a long list scrolls: the numbers are the trains'
        // places among all departures, here the ninth to the eleventh.
        static const DepartureView kLater[] = {
            {"Central", "Hainault", "subway", 21, 0, false, false, 0, 0, 0, 9},
            {"Central", "Epping", "subway", 24, 0, false, false, 0, 0, 0, 10},
            {"Central", "Loughton", "subway", 27, 0, false, false, 0, 0, 0, 11},
        };
        Settings london;
        london.style = Style::London;
        departures(dir, "london_scrolled", london, kLater);
    }

    {
        Frame frame;
        const char* lines[] = {"Keine Daten", "Quelle nicht erreichbar"};
        drawMessage(frame, lines, 2, messageColor(platform));
        save(dir, "message", frame);

        const char* setup[] = {"WLAN beitreten:", "Abfahrtsmonitor", "192.168.4.1"};
        QrCode code;
        makeQrCode("WIFI:T:nopass;S:Abfahrtsmonitor;;", &code);
        drawQrMessage(frame, code, setup, 3, messageColor(platform));
        save(dir, "setup", frame);
        const char* station[] = {"Station suchen:", "192.168.178.42"};
        makeQrCode("http://192.168.178.42/", &code);
        drawQrMessage(frame, code, station, 2, messageColor(platform));
        save(dir, "choose_station", frame);
        for (int step = 0; step < kTestPatternSteps; step++) {
            drawTestPattern(frame, step);
            save(dir, ("test_" + std::to_string(step)).c_str(), frame);
        }
    }

    return g_failed ? 1 : 0;
}
