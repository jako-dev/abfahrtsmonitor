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
    return nowMs - downSince < kShortMs;
}

Buttons::Event Buttons::poll(bool upPressed, bool downPressed, uint32_t nowMs) {
    const bool upTapped = up_.poll(hasUp_ && upPressed, nowMs);
    const bool downTapped = down_.poll(downPressed, nowMs);

    const bool combo = down_.down && (up_.down || !hasUp_);
    if (combo && !combo_) {
        comboSince_ = nowMs;
        resetDone_ = false;
    }
    combo_ = combo;
    if (hasUp_ && up_.down && down_.down) spoiled_ = true;

    if (combo && !resetDone_ && nowMs - comboSince_ >= holdMs_) {
        resetDone_ = true;
        return Reset;
    }
    if (spoiled_) {
        if (!up_.down && !down_.down) spoiled_ = false;
        return None;
    }
    // A board with one button has it for on and off.
    if (upTapped || (!hasUp_ && downTapped)) return Toggle;
    if (downTapped) return Dim;
    return None;
}

int nextBrightness(int current, int max) {
    const int steps[] = {150, 80, 40, 15};
    for (int step : steps) {
        if (step < max && current > step) return step;
    }
    return max;
}

}  // namespace core
