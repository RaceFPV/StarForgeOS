// How the stored RSSI thresholds are resolved from NVS.
//
// The layout changed twice: v1 stored a single `threshold`, v2 stores
// `enter_rssi` / `exit_rssi`. A board that has never seen a threshold, one
// written by the old firmware, and one written by this one all come through
// the same function, which is why it is here and not inline in
// settings_manager.cpp.
#pragma once

#include <cstdint>

namespace sf {

struct StoredThresholds {
  uint8_t enter = 0;
  uint8_t exit = 0;
};

// enter_rssi / exit_rssi are the v2 keys (0 when absent); legacy is the v1
// `threshold` key, already defaulted by the caller. Anything still zero falls
// back to the compiled defaults.
inline StoredThresholds resolveThresholds(uint8_t enter_rssi, uint8_t exit_rssi,
                                          uint8_t legacy_threshold, uint8_t default_enter,
                                          uint8_t default_exit) {
  StoredThresholds t{enter_rssi, exit_rssi};
  if (t.enter == 0 && t.exit == 0) {
    // v1 -> v2 migration: exit sits 20 below enter, or equals it when the
    // value is too low to subtract from.
    t.enter = legacy_threshold;
    t.exit = legacy_threshold > 20 ? static_cast<uint8_t>(legacy_threshold - 20) : legacy_threshold;
  }
  if (t.enter == 0) t.enter = default_enter;
  if (t.exit == 0) t.exit = default_exit;
  return t;
}

// What saveSettings() writes back for the legacy key, so an older build can
// still read the board's setting.
inline uint8_t legacyThresholdByte(uint8_t enter_rssi) { return enter_rssi; }

// The threshold a user picks is ONE number: the ENTER level. EXIT is always
// derived a fixed gap below it — the same gap "Measure noise floor" produces
// (enter = floor+10, exit = floor+4), so the single knob and calibration agree.
// A zero gap is not an option: enter == exit leaves no hysteresis at all and
// noise rippling around the threshold double-counts passes.
inline constexpr uint8_t kExitGap = 6;
inline constexpr uint8_t kMinThreshold = kExitGap + 1;  // smallest enter that leaves exit > 0

inline StoredThresholds thresholdsFromEnter(uint8_t enter) {
  StoredThresholds t;
  t.enter = enter;
  t.exit = enter > kExitGap ? static_cast<uint8_t>(enter - kExitGap) : 0;
  return t;
}

}  // namespace sf
