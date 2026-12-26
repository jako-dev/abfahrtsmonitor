// The panel driven by ESP32-HUB75-MatrixPanel-DMA: the data is clocked out by
// DMA without the CPU, with 8 bits per colour, and the library dims the whole
// panel itself. This is the driver of the ESP32 DevKit build.

#include "board.h"

#if PANEL_DRIVER == PANEL_DRIVER_I2S_DMA

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include "config.h"
#include "panel.h"

namespace panel {

static MatrixPanel_I2S_DMA* matrix = nullptr;
static const char* startErrorText = "";

const char* driverName() { return "ESP32-HUB75-MatrixPanel-DMA"; }
const char* startError() { return startErrorText; }

bool begin() {
    HUB75_I2S_CFG mxconfig(PANEL_WIDTH, PANEL_HEIGHT, PANELS_NUMBER);

    mxconfig.gpio.r1 = R1_PIN;
    mxconfig.gpio.g1 = G1_PIN;
    mxconfig.gpio.b1 = B1_PIN;
    mxconfig.gpio.r2 = R2_PIN;
    mxconfig.gpio.g2 = G2_PIN;
    mxconfig.gpio.b2 = B2_PIN;
    mxconfig.gpio.a = A_PIN;
    mxconfig.gpio.b = B_PIN;
    mxconfig.gpio.c = C_PIN;
    mxconfig.gpio.d = D_PIN;
    mxconfig.gpio.e = E_PIN;
    mxconfig.gpio.lat = LAT_PIN;
    mxconfig.gpio.oe = OE_PIN;
    mxconfig.gpio.clk = CLK_PIN;

    mxconfig.clkphase = false;
    // Wakes panels with FM6126A-type driver chips, which stay dark without
    // it; other panels are not bothered by it.
    mxconfig.driver = HUB75_I2S_CFG::FM6126A;

    // The object stays even if it fails to start: the library ignores every
    // call to a panel that was not started.
    matrix = new MatrixPanel_I2S_DMA(mxconfig);
    if (!matrix->begin()) {
        startErrorText = "not enough memory?";  // the library gives no reason
        return false;
    }
    matrix->clearScreen();
    return true;
}

bool setBrightness(uint8_t brightness) {
    if (matrix) matrix->setBrightness8(brightness);
    return false;  // the library dims what is already on the panel
}

void drawPixel(int x, int y, uint16_t color) {
    if (matrix) matrix->drawPixel(x, y, color);
}

void show() {
    // Nothing to do: every pixel is on the panel as soon as it is drawn.
}

}  // namespace panel

#endif  // PANEL_DRIVER == PANEL_DRIVER_I2S_DMA
