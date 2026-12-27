#pragma once

// ===== Which board this firmware is built for =====
// The firmware runs on more than one board. What differs between them is
// collected here: the pins, the panel driver, the button, and the name the
// update path knows the board by.
//
// The board is chosen by the PlatformIO environment (platformio.ini), which
// passes exactly one BOARD_… flag. A build without one stops here instead of
// falling back to a default: the pins of one board on another is a mistake
// that should not compile.
//
// To add a board: a block below, an environment in platformio.ini named like
// its BOARD_ID, and an entry in BOARDS in .github/workflows/build-firmware.yml.

#include "sdkconfig.h"

// The libraries that can drive the panel (src/panel.h).
#define PANEL_DRIVER_I2S_DMA 1      // ESP32-HUB75-MatrixPanel-DMA
#define PANEL_DRIVER_PROTOMATTER 2  // Adafruit Protomatter

#if (defined(BOARD_ESP32DEV) + defined(BOARD_MATRIXPORTAL_S3)) != 1
#error "Build with exactly one board flag: -D BOARD_ESP32DEV or -D BOARD_MATRIXPORTAL_S3 (see platformio.ini)"
#endif

// BOARD_ID is the name this board goes by wherever a firmware image has to
// be matched to hardware: in the image itself (the board marker, see
// lib/core/src/core_image.h), in the names of the release files
// ("abfahrtsmonitor-<BOARD_ID>.bin") and in the release manifest. It never
// changes for a board that is out there: a device only installs images that
// carry its own ID. 1 to 23 characters out of a-z, 0-9 and '-'.

#if defined(BOARD_ESP32DEV)
// ----- ESP32 DevKit (ESP32-WROOM-32), panel wired by hand -----
#if !CONFIG_IDF_TARGET_ESP32
#error "BOARD_ESP32DEV is an ESP32 board, but this environment builds for another chip"
#endif

#define BOARD_ID "esp32dev"
#define BOARD_NAME "ESP32 DevKit"

// HUB75 wiring, see "Wiring" in the README
#define R1_PIN 25
#define G1_PIN 26
#define B1_PIN 27
#define R2_PIN 14
#define G2_PIN 12
#define B2_PIN 13
#define A_PIN  23
#define B_PIN  19
#define C_PIN  5
#define D_PIN  17
#define E_PIN  -1  // not needed for panels with 32 rows
#define LAT_PIN 4
#define OE_PIN  15
#define CLK_PIN 16

// The buttons (see lib/core/src/core_buttons.h). This board has one that can
// be used: a tap switches the display on or off, and held for
// RESET_HOLD_TIME it resets the device to factory state.
#define UP_BUTTON_PIN -1
#define DOWN_BUTTON_PIN 0
#define RESET_BUTTON_NAME "BOOT"

#define PANEL_DRIVER_DEFAULT PANEL_DRIVER_I2S_DMA

#elif defined(BOARD_MATRIXPORTAL_S3)
// ----- Adafruit MatrixPortal S3 (product 5778), plugs into the panel -----
#if !CONFIG_IDF_TARGET_ESP32S3
#error "BOARD_MATRIXPORTAL_S3 is an ESP32-S3 board, but this environment builds for another chip"
#endif

#define BOARD_ID "matrixportal-s3"
#define BOARD_NAME "Adafruit MatrixPortal S3"

// The board's HUB75 socket, as in Adafruit's guide ("Pinouts") and the
// Protomatter examples for this board.
#define R1_PIN 42
#define G1_PIN 41
#define B1_PIN 40
#define R2_PIN 38
#define G2_PIN 39
#define B2_PIN 37
#define A_PIN  45
#define B_PIN  36
#define C_PIN  48
#define D_PIN  35
#define E_PIN  -1  // GPIO 21 behind a solder jumper; only panels with 64 rows need it
#define LAT_PIN 47
#define OE_PIN  14
#define CLK_PIN 2

// The buttons (see lib/core/src/core_buttons.h): UP switches the display on
// or off, DOWN changes the brightness, and both together, held for
// RESET_HOLD_TIME, reset the device to factory state. They connect to ground
// when pressed and have no pull-up of their own. BOOT (GPIO 0) is not used:
// it cannot be reached once the board sits in the enclosure.
#define UP_BUTTON_PIN 6
#define DOWN_BUTTON_PIN 7
#define RESET_BUTTON_NAME "UP + DOWN"

// Not the library the ESP32 DevKit uses: its README advises against it on
// this very board when WiFi is needed (users report the connection dropping
// while the panel runs). Adafruit's own driver is what the board was made
// for.
#define PANEL_DRIVER_DEFAULT PANEL_DRIVER_PROTOMATTER

#endif

// The driver can be chosen by hand to compare the two on a board:
//   -D PANEL_DRIVER=PANEL_DRIVER_I2S_DMA
#ifndef PANEL_DRIVER
#define PANEL_DRIVER PANEL_DRIVER_DEFAULT
#endif
#if PANEL_DRIVER != PANEL_DRIVER_I2S_DMA && PANEL_DRIVER != PANEL_DRIVER_PROTOMATTER
#error "PANEL_DRIVER must be PANEL_DRIVER_I2S_DMA or PANEL_DRIVER_PROTOMATTER"
#endif
