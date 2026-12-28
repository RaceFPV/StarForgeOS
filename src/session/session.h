// The seat layer — in 4.x the only source of timing state.
//
// v3.x had two: TimingCore (the single-seat RX5808 engine) and this Session
// over the C5 link. The RX5808 path is gone, so Session now owns everything
// the web, the LCD and the export read: per-seat levels and laps, the race
// arm state, the pass thresholds, the selected pilot and the RSSI trace.
#pragma once

#include <cstdint>

#include "config/config.h"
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
  // (user_prefs::pilotCount()), independent of the node's eight slots.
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

  // Store ENTER/EXIT and push them to every seat. Pushed again on every
  // reconnect, so a node reboot does not silently revert to its own defaults.
  bool setThresholds(uint8_t enter, uint8_t exit);
  uint8_t enterRssi() const { return enter_; }
  uint8_t exitRssi() const { return exit_; }

  // Per-pilot threshold override. A seat without an override follows the
  // global pair above (the fallback). seatEnterRssi()/seatExitRssi() always
  // return what a seat actually uses, and every push to the node goes through
  // them, so a global edit still reaches the seats that follow global while an
  // overridden seat keeps its own pair.
  bool setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed = nullptr);
  uint8_t seatEnterRssi(uint8_t seat) const;
  uint8_t seatExitRssi(uint8_t seat) const;
  bool seatThresholdOverride(uint8_t seat) const;
  // Boot: install the NVS overrides without pushing (the connect handler
  // sends the effective pair for every seat).
  void restoreSeatThresholds(const uint8_t* enter, const uint8_t* exit);

  // Race state. Arming is per-race, not per-seat: the node arms every seat at
  // once, and laps only count while armed.
  void startRace();
  void stopRace();
  void clearLaps();
  bool raceActive() const { return armed_; }
  uint32_t raceStartMs() const { return race_start_ms_; }

  // Chronological lap times for a seat, oldest first. Returns how many were
  // written (up to max). lapPeaks() gives the peak recorded with each lap.
  uint8_t lapHistory(uint8_t seat, uint16_t* out, uint8_t max) const;
  uint8_t lapPeaks(uint8_t seat, uint8_t* out, uint8_t max) const;
  // Laps on every seat, for /api/status's lap_count.
  uint16_t totalLaps() const;

  // Which pilot the touchscreen and the web's single-seat fields act on.
  void selectSeat(uint8_t seat);
  uint8_t selectedSeat() const { return selected_; }

  // True while the daughterboard is answering.
  bool linkConnected() const;
  // "c5" while the link is up, "none" otherwise.
  const char* source() const;

  // RSSI trace of the selected seat, oldest first. Clearing on a seat change
  // keeps one trace to one pilot.
  uint32_t rssiHistoryCount() const { return hist_len_; }
  bool rssiHistorySample(uint32_t i, RssiSample& out) const;
  void clearHistory();

 private:
  static constexpr uint32_t UPDATE_MS = 50;

  void updateFromLink(SfLink* link);
  void resetSeatTiming(uint8_t seat);
  void publishSeat(uint8_t seat);
  void recordHistory(uint32_t now);
  SfLink* activeLink() const;

  uint8_t seat_count_ = 8;
  uint32_t last_ms_ = 0;
  bool primed_ = false;
  uint8_t selected_ = 0;
  uint16_t node_laps_[8] = {};      // last count the node reported
  sf::LapTimer lap_[8];             // per-seat timing, best/last and history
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
  uint8_t enter_ = ENTER_RSSI;
  uint8_t exit_ = EXIT_RSSI;
  // Per-pilot override pairs; seat_enter_[i] == 0 means "no override, follow
  // the global pair".
  uint8_t seat_enter_[8] = {};
  uint8_t seat_exit_[8] = {};

  RssiSample* hist_ = nullptr;        // RSSI_HISTORY_SIZE entries, heap
  uint32_t hist_head_ = 0;
  uint32_t hist_len_ = 0;

  SeatSnapshot seats_[8];
};

namespace session_global {
Session* instance();
void setInstance(Session* s);
}  // namespace session_global
