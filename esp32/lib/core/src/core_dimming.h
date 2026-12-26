#pragma once
// Brightness for a panel driver that has none of its own — pure, unit tested
// on the host.
//
// Adafruit's Protomatter driver (the MatrixPortal S3 build) puts a colour on
// the panel as the number says: twice the number is twice the light. It has
// 32 steps per colour channel and no setting for the brightness of the
// whole panel. The picture, however, is drawn in the colours of a computer
// screen, where the numbers follow the eye: half the number looks half as
// bright and is about a fifth of the light. dimmingTable() translates
// between the two and applies the brightness setting on the way; dimColor()
// then picks the driver's step for each channel of a colour.

#include <stddef.h>
#include <stdint.h>

namespace core {

// A colour channel has this many levels, in the picture and in the driver.
const size_t kDimmingLevels = 32;

// One step of the driver, in the units of the table.
const uint16_t kDimmingStep = 256;

// The lowest brightness the table is made for; anything lower, other than 0
// (off), is shown as this. Below it white would be a single step above
// black, and a text could not be told from a lit background.
const uint8_t kDimmingMinBrightness = 13;

// How much light each of a channel's 32 levels is to give at a brightness of
// 0 (off) to 255 (full), in 1/256 of the driver's steps.
//  - A level is turned into light with the CIE 1931 lightness curve. The
//    other panel driver uses the same curve, so both boards show the same
//    colours as far as 32 steps allow.
//  - Brighter never becomes darker: the table only rises, with the level and
//    with the brightness.
void dimmingTable(uint8_t brightness, uint16_t table[kDimmingLevels]);

// An RGB565 colour as the driver is to show it.
//  - Every channel goes to its nearest step. A channel much weaker than the
//    others rounds to off, which keeps a dark blue blue.
//  - A colour too dark for even one step is not dropped: it is shown at the
//    lowest step in its own hue (its strongest channel, and every channel at
//    least half as strong). Dim colours get coarser on a dark panel, but
//    nothing that was drawn disappears.
//  - Green takes part with five bits like red and blue (RGB565 has six for
//    it), so that a grey stays grey at every brightness.
uint16_t dimColor(uint16_t rgb565, const uint16_t table[kDimmingLevels]);

}  // namespace core
