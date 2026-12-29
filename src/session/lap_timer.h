// Per-seat lap timing, driven by crossings the daughterboard reports.
//
// This used to live inline in Session::updateFromLink(), which made it
// impossible to test without a board, a rig and eight receivers. It depends on
// nothing but <stdint.h>, so test/test_native exercises it on the host; the
// rules are the ones that actually matter in a race:
//
//   - the first crossing only starts the clock: it is not a lap;
//   - a crossing sooner than the minimum lap is a bounce, not a lap;
//   - the baseline advances only on an accepted lap, so a noisy edge cannot
//     shorten the lap in progress, and never moves backwards;
//   - crossings before the start belong to no lap;
//   - lap timing runs on the node's clock, so a slow UART cannot stretch a lap;
//   - that clock is 32 bits of microseconds and wraps every 71.6 minutes, so
//     crossings are compared by signed distance, never with < or >.
//
// Each recorded lap also keeps the peak level the seat reported at that
// crossing, so /api/laps and the export can show a peak per lap.
#pragma once

#include <stdint.h>

namespace sf {

class LapTimer {
 public:
  static constexpr uint8_t kHistory = 64;

  void reset() { *this = LapTimer(); }

  // Which laps history() returned: the 1-based number of the first one, and the
  // sum of every lap before it.
  struct Window {
    uint16_t first_lap = 1;
    uint32_t before_ms = 0;
  };

  // A crossing arrived at node time `enter_us`. Returns true when a lap was
  // recorded, with its duration in *lap_ms.
  bool onCrossing(uint32_t enter_us, bool armed, uint32_t min_lap_ms,
                  uint16_t* lap_ms = nullptr, uint8_t peak = 0) {
    // 0 means "the node reported no pass", not "a pass at boot".
    if (enter_us == 0 || !armed) return false;

    // First armed crossing starts the clock; it is not a lap.
    if (last_enter_us_ == 0) {
      last_enter_us_ = enter_us;
      return false;
    }
    // Duplicate or out-of-order frame: never walk the baseline backwards.
    if (static_cast<int32_t>(enter_us - last_enter_us_) <= 0) return false;

    const uint32_t delta_ms = (enter_us - last_enter_us_) / 1000;
    // A bounce. The baseline deliberately stays on the last accepted lap:
    // advancing it here is what turns one noisy edge into a lap that is
    // suspiciously short. MIN_LAP is the declared policy on what counts.
    if (delta_ms < min_lap_ms) return false;

    const uint16_t ms = static_cast<uint16_t>(delta_ms > 65535 ? 65535 : delta_ms);
    record(ms, peak);
    last_enter_us_ = enter_us;
    if (lap_ms) *lap_ms = ms;
    return true;
  }

  // Record a lap directly.
  void record(uint16_t ms, uint8_t peak = 0) {
    last_ms_ = ms;
    if (best_ms_ == 0 || ms < best_ms_) best_ms_ = ms;
    ++laps_;
    total_ms_ += ms;
    hist_[hist_head_] = ms;
    hist_peak_[hist_head_] = peak;
    hist_head_ = static_cast<uint8_t>((hist_head_ + 1) % kHistory);
    if (hist_len_ < kHistory) ++hist_len_;
  }

  uint16_t laps() const { return laps_; }
  uint16_t lastMs() const { return last_ms_; }
  uint16_t bestMs() const { return best_ms_; }
  uint32_t lastEnterUs() const { return last_enter_us_; }

  // The most recent `max` laps, oldest of them first, with the peak recorded for
  // each. Returns how many were written.
  uint8_t history(uint16_t* out, uint8_t max, uint8_t* peaks = nullptr,
                  Window* window = nullptr) const {
    if (!out) return 0;
    const uint8_t n = hist_len_ < max ? hist_len_ : max;
    const uint8_t start = static_cast<uint8_t>((hist_head_ + kHistory - n) % kHistory);
    uint32_t shown_ms = 0;
    for (uint8_t i = 0; i < n; ++i) {
      const uint8_t at = static_cast<uint8_t>((start + i) % kHistory);
      out[i] = hist_[at];
      if (peaks) peaks[i] = hist_peak_[at];
      shown_ms += hist_[at];
    }
    if (window) {
      window->first_lap = static_cast<uint16_t>(laps_ - n + 1);
      window->before_ms = total_ms_ - shown_ms;
    }
    return n;
  }

  // A reconnected node restarts its clock, so its next crossing is "earlier"
  // than the old baseline. Drop only the baseline: laps, best and history stay.
  void rebase() { last_enter_us_ = 0; }

 private:
  uint32_t last_enter_us_ = 0;
  uint32_t total_ms_ = 0;   // every lap since reset(), including evicted ones
  uint16_t laps_ = 0;
  uint16_t last_ms_ = 0;
  uint16_t best_ms_ = 0;
  uint16_t hist_[kHistory] = {};
  uint8_t hist_peak_[kHistory] = {};
  uint8_t hist_head_ = 0;
  uint8_t hist_len_ = 0;
};

}  // namespace sf
