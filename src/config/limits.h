// Limits and choices every layer has to agree on: NVS settings, the session,
// the web API and the touchscreen. Plain C++, so the host tests include it too.
//
// config.h holds what a board or a build can change (pins, features, Wi-Fi,
// timeouts). This header holds what the product fixes.
#pragma once

#include <cstdint>

namespace cfg {

// Seats on one daughterboard, and so the most pilots a board can track. It is
// also a wire constant (8 slots in link/frame.h and link/c5mk_proto.h), so it
// cannot grow without a new link protocol version.
inline constexpr uint8_t kMaxSeats = 8;

// What the node accepts for one seat (T_SET_FREQ NAKs anything outside it).
// LowRace starts at 5362, hence wider than the RX5808-era 5645..5945.
inline constexpr int kSeatFreqMin = 5000;
inline constexpr int kSeatFreqMax = 6000;

// Start countdown lengths, in seconds; the first is the default.
inline constexpr uint8_t kCountdowns[] = {5, 10, 15};

inline constexpr bool isCountdown(uint8_t s) {
    for (uint8_t c : kCountdowns) {
        if (s == c) return true;
    }
    return false;
}

}  // namespace cfg
