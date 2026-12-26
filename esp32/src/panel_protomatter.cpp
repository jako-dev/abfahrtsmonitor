// The panel driven by Adafruit Protomatter, the driver Adafruit writes for its
// own matrix boards. This is the driver of the MatrixPortal S3 build.
//
// Compared with the other driver it is plainer: five bits per colour, no
// colour correction and no brightness setting. Both are added here before a
// pixel is handed over (lib/core/src/core_dimming.h), which is why a change
// of brightness means drawing the picture again.
//
// Panels with FM6126A-type driver chips, which stay dark until they are
// woken, need nothing extra: Protomatter sends the wake-up sequence on
// every start (_PM_resetFM6126A in its core.c).

#include "board.h"

#if PANEL_DRIVER == PANEL_DRIVER_PROTOMATTER

#include <Arduino.h>
#include <Adafruit_Protomatter.h>

#include "config.h"
#include "core_dimming.h"
#include "panel.h"

namespace panel {

static uint8_t rgbPins[] = {R1_PIN, G1_PIN, B1_PIN, R2_PIN, G2_PIN, B2_PIN};
// Four address lines select one of 16 row pairs: a panel with 32 rows.
static uint8_t addressPins[] = {A_PIN, B_PIN, C_PIN, D_PIN};
static_assert(PANEL_HEIGHT == 32, "the address lines above are those of a panel with 32 rows");

// Set once the driver runs. show() waits for the driver's interrupt to swap
// the picture in, so it must never be called on a driver that did not start.
static Adafruit_Protomatter* matrix = nullptr;
static uint16_t levels[core::kDimmingLevels];
static const char* startErrorText = "";

const char* driverName() { return "Adafruit Protomatter"; }
const char* startError() { return startErrorText; }

bool begin() {
    core::dimmingTable(255, levels);

    // Width of the whole chain, 5 bit planes, one chain of panels, two
    // buffers so that a picture is swapped in whole.
    // Five planes are the 32 levels per colour that dimColor() hands over.
    // The driver has a sixth, but it would add no level and halve the
    // refresh rate, which for a chain this wide is then below 100 Hz.
    Adafruit_Protomatter* created = new Adafruit_Protomatter(
        MATRIX_WIDTH, 5, 1, rgbPins, sizeof(addressPins), addressPins,
        CLK_PIN, LAT_PIN, OE_PIN, true);
    const ProtomatterStatus status = created->begin();
    if (status != PROTOMATTER_OK) {
        startErrorText = status == PROTOMATTER_ERR_PINS     ? "pins the driver cannot use together"
                         : status == PROTOMATTER_ERR_MALLOC ? "not enough memory"
                                                            : "bad argument";
        delete created;
        return false;
    }
    created->fillScreen(0);
    created->show();
    matrix = created;
    return true;
}

bool setBrightness(uint8_t brightness) {
    core::dimmingTable(brightness, levels);
    return true;  // only pixels drawn from now on are dimmed
}

void drawPixel(int x, int y, uint16_t color) {
    if (matrix) matrix->drawPixel(x, y, core::dimColor(color, levels));
}

void show() {
    if (matrix) matrix->show();
}

}  // namespace panel

#endif  // PANEL_DRIVER == PANEL_DRIVER_PROTOMATTER
