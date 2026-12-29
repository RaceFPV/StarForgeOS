// The seat layer — in 4.x the only source of timing state.
//
// v3.x had two: TimingCore (the single-seat RX5808 engine) and this Session
// over the C5 link. The RX5808 path is gone, so Session now owns everything
// the web, the LCD and the export read: per-seat levels and laps, the race
// arm state, the pass thresholds, the selected pilot and the RSSI trace.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>

#include "config/config.h"
#include "config/limits.h"
#include "config/settings_rules.h"
#include "session/lap_timer.h"

class SfLink;

struct SeatSnapshot {
  uint8_t index = 0;
  bool present = false;
  uint8_t rssi = 0;
  uint8_t enter = 0;
  uint8_t exit = 0;
  uint8_t peak = 0;
  uint16_t laps = 0;
  uint16_t mhz = 0;          // 0 when the node has not reported one
  uint32_t last_pass_ms = 0;
  uint16_t last_lap_ms = 0;   // 0 until a second pass arrives
  uint16_t best_lap_ms = 0;
};

// One point of the RSSI trace (the selected seat).
struct RssiSample {
  uint32_t timestamp_ms = 0;
  uint8_t rssi = 0;
};

class Session {
 public:
  void begin();
  // Heap-allocates the RSSI trace. Call after Wi-Fi is up (before the web
  // server), so the block comes from an unfragmented heap.
  bool beginHistory();

  // Call from the main loop. Throttled to 20 Hz: the link is a ~10 Hz source,
  // and polling it every loop starved the RX task and tripped the watchdog.
  void update();

  // How many pilots the board is tracking, 1..8: the stored preference
  // (settings::pilotCount()), independent of the node's eight slots.
  uint8_t seatCount() const { return seat_count_; }
  // Change the count (persisted in NVS). Seats that no longer exist lose their
  // lap state, and the selection falls back to P1 when it was one of them.
  // update() pushes the new seat table to the daughterboard.
  bool setPilotCount(uint8_t n);
  SeatSnapshot seat(uint8_t i) const;

  // Step a seat up one Raceband channel (wraps at R8) and tell the node.
  bool bumpSeatFrequency(uint8_t seat, int dir = 1);
  // Set one seat to an explicit frequency.
  bool setSeatFrequency(uint8_t seat, uint16_t mhz);

  // Save ENTER/EXIT and push them to every seat; true when a daughterboard took
  // them. The one path for the web, the LCD and calibration. Pushed again on every
  // reconnect, so a node reboot does not silently revert to its own defaults.
  bool setThresholds(uint8_t enter, uint8_t exit);
  sf::StoredThresholds thresholds() const;

  // Per-pilot threshold override. A seat without an override follows the
  // global pair above (the fallback). seatThresholds() always returns what a
  // seat actually uses (`own` tells which), and every push to the node goes
  // through it, so a global edit still reaches the seats that follow global while an
  // overridden seat keeps its own pair. enter == 0 clears the override. Saved.
  bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed = nullptr);
  sf::StoredThresholds seatThresholds(uint8_t seat, bool* own = nullptr) const;
  // Race state. Arming is per-race, not per-seat: the node arms every seat at
  // once, and laps only count while armed.
  void startRace();
  void stopRace();
  void clearLaps();
  bool raceActive() const;
  uint32_t raceStartMs() const;

  // The last `max` laps of a seat, oldest of them first, with the peak recorded
  // for each and where the window starts. Returns how many were written.
  uint8_t lapHistory(uint8_t seat, uint16_t* out, uint8_t max, uint8_t* peaks = nullptr,
                     sf::LapTimer::Window* window = nullptr) const;
  // Laps on every seat, for /api/status's lap_count.
  uint16_t totalLaps() const;

  // Which pilot the touchscreen and the web's single-seat fields act on.
  void selectSeat(uint8_t seat);
  uint8_t selectedSeat() const { return selected_; }

  // True while the daughterboard is answering.
  bool linkConnected() const;
  // "c5" while the link is up, "none" otherwise.
  const char* source() const;

  // RSSI trace of the selected seat. Samples are addressed by a sequence number
  // that only ever grows until the trace is cleared, so a response that takes a
  // second to stream keeps its place while the ring moves on. A sample that has
  // been overwritten or cleared answers false. Clearing on a seat change keeps
  // one trace to one pilot.
  struct HistoryRange {
    uint32_t first = 0;
    uint32_t count = 0;
  };
  HistoryRange rssiHistory() const;
  bool rssiHistorySample(uint32_t seq, RssiSample& out) const;
  void clearHistory();

 private:
  static constexpr uint32_t UPDATE_MS = 50;

  void updateFromLink(SfLink* link);
  void resetSeatTiming(uint8_t seat);
  void nodeRestarted(SfLink* link);
  bool pushThresholds(SfLink* link);
  void recordHistory(uint32_t now);
  SfLink* activeLink() const;

  // Everything below is shared by the main loop, the HTTP task and the LCD
  // task. State is read and written under the Guard in session.cpp; the fields
  // marked "main loop" are touched by update() alone.
  //
  // A settings change is three steps (state, NVS, daughterboard) that must not
  // interleave with another one, or the board would end up running a different
  // value from the one saved. Taken before the Guard, never inside it.
  std::mutex change_mu_;

  std::atomic<uint8_t> seat_count_{cfg::kMaxSeats};
  uint32_t last_ms_ = 0;              // main loop
  bool primed_ = false;               // main loop
  std::atomic<uint8_t> selected_{0};
  uint16_t node_laps_[cfg::kMaxSeats] = {};      // last count the node reported
  uint8_t node_boots_ = 0;                       // main loop: reboots seen by the link
  sf::LapTimer lap_[cfg::kMaxSeats];             // per-seat timing, best/last and history
  bool armed_ = false;
  bool link_was_connected_ = false;   // to push thresholds once per connection
  // A node that reboots inside the link's 3 s timeout never looks disconnected:
  // it comes back with every seat at frequency 0, which it reports as rssi 1.
  // The host then shows a flat board until it is restarted, because nothing ever
  // re-sends the table. Track how long the whole board has looked un-tuned.
  bool ever_lively_ = false;          // has any seat ever reported a real level
  uint32_t all_off_since_ms_ = 0;     // 0 = not currently all-off
  // +1 arm / -1 disarm, applied from update() on the main task.
  // Sending on the link from the HTTP task reboots the board.
  int8_t pending_arm_ = 0;
  uint32_t race_start_ms_ = 0;
  sf::StoredThresholds thr_{ENTER_RSSI, EXIT_RSSI};
  // Per-pilot override pairs; enter == 0 means "no override, follow the global
  // pair".
  sf::StoredThresholds seat_thr_[cfg::kMaxSeats];

  RssiSample* hist_ = nullptr;        // RSSI_HISTORY_SIZE entries, heap
  uint32_t hist_total_ = 0;           // samples written since the last clear

  SeatSnapshot seats_[cfg::kMaxSeats];
};

namespace session_global {
Session* instance();
void setInstance(Session* s);
}  // namespace session_global
