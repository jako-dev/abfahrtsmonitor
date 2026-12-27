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
//   reset combo    resetHeldMs(), read by ResetCountdown below
//
// On a board with both buttons the combo is both at once: either alone is
// within easy reach of a finger, and holding one must not wipe the settings.
// On a board with one button it is that one.
class Buttons {
public:
    enum Event : uint8_t { None, Toggle, Dim };

    explicit Buttons(bool hasUp) : hasUp_(hasUp) {}

    // A press shorter than this is a tap. The reset combo shows its countdown
    // from here on, so that no press is both.
    static constexpr uint32_t kTapMs = 1000;

    // `nowMs` may wrap around.
    Event poll(bool upPressed, bool downPressed, uint32_t nowMs);
    // How long the reset combo has been held, 0 if it is not.
    uint32_t resetHeldMs(uint32_t nowMs) const { return combo_ ? nowMs - comboSince_ : 0; }

private:
    static constexpr uint32_t kDebounceMs = 30;

    struct Button {
        bool raw = false;
        bool down = false;
        uint32_t rawSince = 0;
        uint32_t downSince = 0;
        // True on the poll that sees a tap end.
        bool poll(bool pressed, uint32_t nowMs);
    };

    bool hasUp_;
    Button up_, down_;
    bool combo_ = false;
    bool spoiled_ = false;  // both were down: releasing them is not a tap
    uint32_t comboSince_ = 0;
};

// Decides when holding the reset combo resets. The buttons are read by a
// timer, but the countdown is drawn by the main loop, which can stand still
// for seconds. The settings are only wiped after the countdown was on the
// display and while the combo is still held, so that there was always a
// chance to let go.
class ResetCountdown {
public:
    // `holdMs`: how long the combo is held in all if nothing gets in the way.
    explicit ResetCountdown(uint32_t holdMs) : showMs_(holdMs - Buttons::kTapMs) {}

    // For the one who draws: the seconds left to show, 0 if there is nothing
    // to show. The countdown runs from the first call that returns some.
    int show(uint32_t heldMs, uint32_t nowMs);
    // True once the countdown has run out with the combo still held.
    bool due(uint32_t heldMs, uint32_t nowMs);

private:
    // Forgets a countdown whose buttons were let go since the last look, also
    // if they are down again by now.
    void follow(uint32_t heldMs, uint32_t nowMs);

    uint32_t showMs_;
    bool shown_ = false;
    uint32_t shownSince_ = 0;
};

// The brightness after `current` when the Dim button is tapped: a few steps
// from bright to dark and round again.
int nextBrightness(int current, int max);

}  // namespace core
