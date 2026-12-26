#include "display_style.h"

#include <string.h>

namespace display {

namespace {

const char* const kStyleIds[kStyleCount] = {
    "led_matrix", "bvg_platform", "bvg_compact", "vrr", "bogestra", "schwebebahn", "kvb",
    "mvg",        "hochbahn",     "vgf",         "db",  "sbahn_berlin", "london",
};
const char* const kThemeIds[kThemeCount] = {"bvg",   "bvg_white", "amber",
                                            "red",   "green",     "custom"};

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

const char* styleId(Style style) {
    const int i = (int)style;
    return (i >= 0 && i < kStyleCount) ? kStyleIds[i] : kStyleIds[0];
}

bool styleFromId(const char* id, Style* out) {
    if (!id) return false;
    for (int i = 0; i < kStyleCount; i++) {
        if (strcmp(id, kStyleIds[i]) == 0) {
            *out = (Style)i;
            return true;
        }
    }
    return false;
}

const char* themeId(Theme theme) {
    const int i = (int)theme;
    return (i >= 0 && i < kThemeCount) ? kThemeIds[i] : kThemeIds[0];
}

bool themeFromId(const char* id, Theme* out) {
    if (!id) return false;
    for (int i = 0; i < kThemeCount; i++) {
        if (strcmp(id, kThemeIds[i]) == 0) {
            *out = (Theme)i;
            return true;
        }
    }
    return false;
}

bool parseHexColor(const char* text, uint32_t* out) {
    if (!text || text[0] != '#' || strlen(text) != 7) return false;
    uint32_t value = 0;
    for (int i = 1; i < 7; i++) {
        const int d = hexDigit(text[i]);
        if (d < 0) return false;
        value = (value << 4) | (uint32_t)d;
    }
    *out = value;
    return true;
}

void formatHexColor(uint32_t color, char* out) {
    static const char kDigits[] = "0123456789abcdef";
    out[0] = '#';
    for (int i = 0; i < 6; i++) out[1 + i] = kDigits[(color >> (20 - 4 * i)) & 0xF];
    out[7] = '\0';
}

bool isUsableLedColor(uint32_t color) {
    if (color > 0xFFFFFF) return false;
    const unsigned r = (color >> 16) & 0xFF, g = (color >> 8) & 0xFF, b = color & 0xFF;
    const unsigned brightest = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return brightest >= 0x60;
}

uint32_t ledColor24(const Settings& settings) {
    switch (settings.theme) {
        case Theme::BvgWhite: return 0xFFFFFF;
        case Theme::Amber:    return 0xFFA31A;
        case Theme::Red:      return 0xFF2200;
        case Theme::Green:    return 0x33FF33;
        case Theme::Custom:
            return isUsableLedColor(settings.customColor) ? settings.customColor
                                                          : kDefaultCustomColor;
        case Theme::Bvg:
        default:              return 0xF0D722;  // signal yellow, RAL 1023
    }
}

bool usesTheme(Style style) {
    return style == Style::BvgPlatform || style == Style::BvgCompact;
}

uint32_t textColor24(const Settings& settings) {
    switch (settings.style) {
        case Style::BvgPlatform:
        case Style::BvgCompact:  return ledColor24(settings);
        case Style::Vrr:
        case Style::Bogestra:    return 0xFFB000;  // the amber of the Rhine-Ruhr displays
        case Style::Schwebebahn: return 0xFF8A20;
        case Style::Hochbahn:    return 0xFF1428;
        case Style::Vgf:         return 0xF5F02D;
        case Style::London:      return 0xFF9A1E;
        case Style::Kvb:
        case Style::Mvg:
        case Style::Db:
        case Style::SbahnBerlin: return 0xFFFFFF;
        case Style::LedMatrix:
        default:                 return 0xFFCC00;
    }
}

uint32_t backgroundColor24(Style style) {
    switch (style) {
        case Style::Mvg:         return 0x000070;
        case Style::Db:          return 0x001448;
        case Style::SbahnBerlin: return 0x0A0C6E;
        default:                 return 0x000000;
    }
}

int rowsFor(Style style) {
    switch (style) {
        case Style::Vrr:         return 4;
        case Style::BvgPlatform:
        case Style::Schwebebahn:
        case Style::Mvg:
        case Style::Hochbahn:
        case Style::Vgf:
        case Style::Db:
        case Style::SbahnBerlin: return 2;
        default:                 return 3;
    }
}

}  // namespace display
