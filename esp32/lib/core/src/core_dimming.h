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

// One step of the driver, in the units of Dimming::steps.
const uint16_t kDimmingStep = 256;

// The lowest brightness the table is made for; anything lower, other than 0
// (off), is shown as this. Below it white would be a single step above
// black, and a text could not be told from a lit background.
const uint8_t kDimmingMinBrightness = 13;

// What dimmingTable() works out for one brightness, per level of a channel.
struct Dimming {
    // The light the level stands for, 0 to 65535, whatever the brightness.
    // The CIE 1931 lightness curve, which the other panel driver uses too:
    // both boards show the same colours as far as 32 steps allow.
    uint16_t light[kDimmingLevels];
    // That light at this brightness, in 1/256 of the driver's steps.
    uint16_t steps[kDimmingLevels];
};

// The table for a brightness of 0 (off) to 255 (full). Brighter never
// becomes darker: both columns only rise with the level, and the steps with
// the brightness.
void dimmingTable(uint8_t brightness, Dimming& dimming);

// An RGB565 colour as the driver is to show it.
//  - Every channel goes to its nearest step. A channel much weaker than the
//    others rounds to off, which keeps a dark blue blue.
//  - A colour darker than one step is not dropped: it is shown at the lowest
//    step in its own hue (its strongest channel, and every channel with at
//    least half its light). Dim colours get coarser on a dark panel, but
//    no colour that is lit goes dark. (Two colours next to each other can
//    still become the same colour.)
//  - More brightness never makes a channel of a colour darker.
//  - Green takes part with five bits like red and blue (RGB565 has six for
//    it), so that a grey stays grey at every brightness.
uint16_t dimColor(uint16_t rgb565, const Dimming& dimming);

}  // namespace core
