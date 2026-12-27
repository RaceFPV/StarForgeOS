#pragma once
// A view over whichever receiver is active.
//
// TimingCore stays the single-seat SPI engine. This layer presents one seat in
// that mode and up to eight in C5 mode, so the UI and the web page stop caring
// which is running. See docs/decisions/0001-session-layer.md - the rule is that
// TimingCore is never refactored to serve this.

#include <cstdint>

#include "config/config.h"
#include "session/lap_timer.h"

#if SF_MULTIPILOT

class TimingCore;
class SfLink;

struct SeatSnapshot {
  uint8_t index = 0;
  bool present = false;
  uint8_t rssi = 0;
  uint8_t enter = 0;
  uint8_t exit = 0;
  uint8_t peak = 0;
  uint16_t laps = 0;
  uint16_t mhz = 0;          // 0 when the source does not report it
  uint32_t last_pass_ms = 0;
  uint16_t last_lap_ms = 0;   // 0 until a second pass arrives
  uint16_t best_lap_ms = 0;
};

class Session {
 public:
  void begin(TimingCore* core);

  // Call from the main loop. Throttled internally: the link is a 10 Hz source,
  // and polling it every loop starved the RX task and tripped the watchdog.
  void update();

  uint8_t seatCount() const { return seat_count_; }
  // Step a seat up one Raceband channel (wraps at R8) and tell the node.
  // Returns false when the active receiver is not the link.
  bool bumpSeatFrequency(uint8_t seat, int dir = 1);

  // Set one seat to an explicit frequency (band/channel edits).
  bool setSeatFrequency(uint8_t seat, uint16_t mhz);

  // Push ENTER/EXIT to every seat on the node.
  bool setThresholds(uint8_t enter, uint8_t exit);

  // Race state. Arming is per-race, not per-seat: the node arms every seat at
  // once, and laps only count while armed.
  void startRace();
  void stopRace();
  bool raceActive() const { return armed_; }
  void clearLaps();

  // Chronological lap times for a seat, oldest first. Returns how many were
  // written (up to max).
  uint8_t lapHistory(uint8_t seat, uint16_t* out, uint8_t max) const;

  // Which pilot the touchscreen settings act on (0-based).
  void selectSeat(uint8_t seat) { selected_ = seat < 8 ? seat : 0; }
  uint8_t selectedSeat() const { return selected_; }
  SeatSnapshot seat(uint8_t i) const;

  // "spi", "c5", or "none" - mirrors the active receiver.
  const char* source() const;

 private:
  static constexpr uint32_t UPDATE_MS = 50;

  void updateFromCore();
  void updateFromLink(uint8_t seats);

  TimingCore* core_ = nullptr;
  uint8_t seat_count_ = 1;
  uint32_t last_ms_ = 0;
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
  void resetSeatTiming(uint8_t seat);
  void publishSeat(uint8_t seat);
  // The one place that decides whether the daughterboard is usable right now.
  SfLink* activeLink() const;
  bool primed_ = false;
  SeatSnapshot seats_[8];
};

namespace session_global {
Session* instance();
void setInstance(Session* s);
}  // namespace session_global

#endif  // SF_MULTIPILOT
