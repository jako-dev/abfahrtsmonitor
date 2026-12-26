#pragma once

// ===== The LED panel =====
// One interface in front of whichever library drives the HUB75 panel on this
// board (src/board.h picks it). The rest of the firmware draws into a frame
// and hands it over pixel by pixel; it never sees the library.
//
// Only loop() and what it calls may use these functions (see presentFrame()
// in main.cpp).

#include <stdint.h>

namespace panel {

// Starts the driver with a dark panel. False if it could not start: the
// other functions then do nothing, so the device still comes up and can be
// reached through the portal.
bool begin();

// Why begin() failed, in a few words; an empty string otherwise. begin()
// itself prints nothing: main.cpp reports the result, on the serial log and
// in /api/status.
const char* startError();

// The library in use, for the serial log and /api/status.
const char* driverName();

// Brightness of the whole panel, 0 (off) to 255.
// Returns true if the picture has to be drawn again for the change to show:
// a driver without a brightness control of its own darkens the colours it
// is given instead.
bool setBrightness(uint8_t brightness);

// One pixel in RGB565. It shows with the next show().
void drawPixel(int x, int y, uint16_t color);

// Puts everything drawn since the last call on the panel.
void show();

}  // namespace panel
