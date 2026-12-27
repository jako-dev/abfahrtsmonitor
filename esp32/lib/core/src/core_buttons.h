#pragma once
// The buttons on the board — pure, unit tested on the host.

#include <stdint.h>

namespace core {

// Turns the level of two push buttons, read every few milliseconds, into
// what the person wants. The board may have only one of them; the other then
// always reads as not pressed.
//
//   up, short      Toggle: display on or off
//   down, short    Dim: next brightness
//   reset combo    Reset, once it was held for `resetHoldMs`
//
// On a board with both buttons the combo is both at once: either alone is
// within easy reach of a finger, and holding one must not wipe the settings.
// On a board with one button it is that one.
class Buttons {
public:
    enum Event : uint8_t { None, Toggle, Dim, Reset };

    Buttons(bool hasUp, uint32_t resetHoldMs) : hasUp_(hasUp), holdMs_(resetHoldMs) {}

    // `nowMs` may wrap around.
    Event poll(bool upPressed, bool downPressed, uint32_t nowMs);
    // How long the reset combo has been held, 0 if it is not.
    uint32_t resetHeldMs(uint32_t nowMs) const { return combo_ ? nowMs - comboSince_ : 0; }

private:
    static constexpr uint32_t kDebounceMs = 30;
    static constexpr uint32_t kShortMs = 1500;  // longer is no tap

    struct Button {
        bool raw = false;
        bool down = false;
        uint32_t rawSince = 0;
        uint32_t downSince = 0;
        // True on the poll that sees a tap end.
        bool poll(bool pressed, uint32_t nowMs);
    };

    bool hasUp_;
    uint32_t holdMs_;
    Button up_, down_;
    bool combo_ = false;
    bool resetDone_ = false;
    bool spoiled_ = false;  // both were down: releasing them is not a tap
    uint32_t comboSince_ = 0;
};

// The brightness after `current` when the Dim button is tapped: a few steps
// from bright to dark and round again.
int nextBrightness(int current, int max);

}  // namespace core
