// What a seat's reported level means.
//
// The daughterboard's SeatEngine reports 1 for a seat it is not sampling -
// either its frequency is 0 (unprogrammed) or no sample arrived in the last
// 250 ms (shownLevel() floors at 1). Both look identical over the wire, and
// both mean "this seat is not hearing anything right now".
//
// Pure, so the rule is pinned by a host test rather than by memory.
#pragma once

#include <stdint.h>

namespace sf {

inline constexpr uint8_t kSeatUntunedLevel = 1;

inline bool seatIsUntuned(uint8_t level) { return level <= kSeatUntunedLevel; }

// True when every seat in the range is untuned. A zero-length range is false:
// "no seats" is not "every seat is broken".
inline bool allSeatsUntuned(const uint8_t* levels, uint8_t count) {
    if (!levels || count == 0) return false;
    for (uint8_t i = 0; i < count; ++i) {
        if (!seatIsUntuned(levels[i])) return false;
    }
    return true;
}

}  // namespace sf
