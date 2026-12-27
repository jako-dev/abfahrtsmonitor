#pragma once
// Why the display has no departures to show — pure, unit tested on the host.

#include <stdint.h>

namespace core {

enum class BoardNote : uint8_t {
    Waiting,       // the first answer is still on its way
    NoWifi,        // the network is gone
    NoClock,       // the time is not known yet
    NoStation,     // nothing to show departures of
    OtherSource,   // every station was saved under another data source
    AllFiltered,   // every transport type is switched off
    NoDepartures,  // asked and answered: nothing leaves
    Unreachable    // asked, and no usable answer
};

struct BoardFacts {
    bool wifi = false;
    bool clock = false;
    int stations = 0;
    int usableStations = 0;   // those the active source knows
    bool anyProduct = true;   // at least one transport type is switched on
    bool answered = false;    // the last round of requests got an answer
    bool failed = false;      // the last round got none
};

// The one thing to tell the reader, the most fundamental first.
BoardNote boardNote(const BoardFacts& facts);

}  // namespace core
