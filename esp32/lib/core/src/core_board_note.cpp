#include "core_board_note.h"

namespace core {

BoardNote boardNote(const BoardFacts& facts) {
    if (!facts.wifi) return BoardNote::NoWifi;
    if (facts.stations == 0) return BoardNote::NoStation;
    if (facts.usableStations == 0) return BoardNote::OtherSource;
    if (!facts.anyProduct) return BoardNote::AllFiltered;
    if (!facts.clock) return BoardNote::NoClock;
    if (facts.failed) return BoardNote::Unreachable;
    if (facts.answered) return BoardNote::NoDepartures;
    return BoardNote::Waiting;
}

}  // namespace core
