#pragma once
// Brightness for a panel driver that has none of its own — pure, unit tested
// on the host.
//
// Adafruit's Protomatter driver (the MatrixPortal S3 build) puts a colour on
// the panel as the number says: twice the number is twice the light. It has
// five bits per colour channel and no setting for the brightness of the
// whole panel. The picture, however, is drawn in the colours of a computer
// screen, where the numbers follow the eye: half the number looks half as
// bright and is about a fifth of the light. dimmingTable() translates
// between the two and applies the brightness setting on the way.

#include <stddef.h>
#include <stdint.h>

namespace core {

// A colour channel has this many levels as far as the driver is concerned.
const size_t kDimmingLevels = 32;

// What to hand the driver for each of a channel's 32 levels, at a brightness
// of 0 (off) to 255 (full).
//  - A level is turned into light with the CIE 1931 lightness curve. The
//    other panel driver uses the same curve, so both boards show the same
//    colours.
//  - Brighter never becomes darker: the table only rises.
//  - A level other than 0 stays at least 1 unless the brightness is 0. On a
//    dark panel dim colours get coarser, but nothing that was drawn
//    disappears.
void dimmingTable(uint8_t brightness, uint8_t table[kDimmingLevels]);

// An RGB565 colour sent through the table. Green takes part with five bits
// like red and blue (the driver would have six for it), so that a grey
// stays grey at every brightness.
uint16_t dimColor(uint16_t rgb565, const uint8_t table[kDimmingLevels]);

}  // namespace core
