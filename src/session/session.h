#pragma once
// A view over whichever receiver is active.
//
// TimingCore stays the single-seat SPI engine. This layer presents one seat in
// that mode and up to eight in C5 mode, so the UI and the web page stop caring
// which is running. See docs/decisions/0001-session-layer.md - the rule is that
// TimingCore is never refactored to serve this.

#include <cstdint>

class TimingCore;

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
};

class Session {
 public:
  void begin(TimingCore* core);

  // Call from the main loop; cheap, no allocation.
  void update();

  uint8_t seatCount() const { return seat_count_; }
  SeatSnapshot seat(uint8_t i) const;

  // "spi", "c5", or "none" - mirrors the active receiver.
  const char* source() const;

 private:
  void updateFromCore();
  void updateFromLink(uint8_t seats);

  TimingCore* core_ = nullptr;
  uint8_t seat_count_ = 1;
  SeatSnapshot seats_[8];
};

namespace session_global {
Session* instance();
void setInstance(Session* s);
}  // namespace session_global
