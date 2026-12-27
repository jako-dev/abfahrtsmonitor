#include "core_buttons.h"

namespace core {

bool Buttons::Button::poll(bool pressed, uint32_t nowMs) {
    if (pressed != raw) {
        raw = pressed;
        rawSince = nowMs;
        return false;
    }
    if (raw == down || nowMs - rawSince < kDebounceMs) return false;
    down = raw;
    if (down) {
        downSince = nowMs;
        return false;
    }
    return nowMs - downSince < kTapMs;
}

Buttons::Event Buttons::poll(bool upPressed, bool downPressed, uint32_t nowMs) {
    const bool upTapped = up_.poll(hasUp_ && upPressed, nowMs);
    const bool downTapped = down_.poll(downPressed, nowMs);

    const bool combo = down_.down && (up_.down || !hasUp_);
    if (combo && !combo_) comboSince_ = nowMs;
    combo_ = combo;
    if (hasUp_ && up_.down && down_.down) spoiled_ = true;

    if (spoiled_) {
        if (!up_.down && !down_.down) spoiled_ = false;
        return None;
    }
    // A board with one button has it for on and off.
    if (upTapped || (!hasUp_ && downTapped)) return Toggle;
    if (downTapped) return Dim;
    return None;
}

void ResetCountdown::follow(uint32_t heldMs, uint32_t nowMs) {
    // Held for less time than the countdown is old: pressed anew.
    if (shown_ && (heldMs < Buttons::kTapMs || heldMs < nowMs - shownSince_)) shown_ = false;
}

int ResetCountdown::show(uint32_t heldMs, uint32_t nowMs) {
    follow(heldMs, nowMs);
    if (heldMs < Buttons::kTapMs) return 0;
    if (!shown_) {
        shown_ = true;
        shownSince_ = nowMs;
    }
    const uint32_t passed = nowMs - shownSince_;
    return passed >= showMs_ ? 1 : (int)((showMs_ - passed + 999) / 1000);
}

bool ResetCountdown::due(uint32_t heldMs, uint32_t nowMs) {
    follow(heldMs, nowMs);
    return shown_ && nowMs - shownSince_ >= showMs_;
}

int nextBrightness(int current, int max) {
    const int steps[] = {150, 80, 40, 15};
    for (int step : steps) {
        if (step < max && current > step) return step;
    }
    return max;
}

}  // namespace core
