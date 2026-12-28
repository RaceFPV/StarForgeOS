// Noise-floor calibration maths.
//
// The stock EXIT_RSSI of 100 sits *below* this receiver's idle level (118-121),
// so a pair taken from the constants never releases and no lap is ever counted.
// Calibration measures the idle floor and derives the pair instead.
//
// Pure, so test/test_native can pin the numbers that actually hurt:
//   - a floor of 128+ usually means something was transmitting during the
//     measurement; the derived pair then sits above real passes and the timer
//     looks deaf (seen live as enter=138 exit=132),
//   - EXIT must stay clear of ENTER or the gate has no hysteresis at all.
#pragma once

#include <stdint.h>

#include "config/settings_rules.h"

namespace sf {

inline constexpr uint8_t kEnterMargin = 10;   // headroom above the loudest idle seat
inline constexpr uint8_t kExitMargin = 4;     // release threshold
inline constexpr uint8_t kHysteresis = 2;     // minimum ENTER - EXIT
inline constexpr uint8_t kFloorWarn = 128;    // a floor this loud is suspicious

// Calibration's pair must be the one thresholdsFromEnter() derives from the
// same ENTER, or the single threshold knob and "Measure noise floor" would
// disagree by a few counts.
static_assert(kEnterMargin - kExitMargin == kExitGap,
              "calibration margin gap must equal sf::kExitGap");

struct ThresholdPair {
    uint8_t enter = 0;
    uint8_t exit = 0;
    bool floor_high = false;
};

inline ThresholdPair deriveThresholds(uint16_t floor_rssi) {
    ThresholdPair p;
    int enter = static_cast<int>(floor_rssi) + kEnterMargin;
    if (enter > 255) enter = 255;
    int exit = static_cast<int>(floor_rssi) + kExitMargin;
    if (exit > enter - kHysteresis) exit = enter - kHysteresis;
    if (exit < 0) exit = 0;

    p.enter = static_cast<uint8_t>(enter);
    p.exit = static_cast<uint8_t>(exit);
    p.floor_high = floor_rssi >= kFloorWarn;
    return p;
}

}  // namespace sf
