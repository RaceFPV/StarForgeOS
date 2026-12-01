#pragma once
// StarForge C5 daughterboard link - UART driver and discovery.
//
// Owns the wire only: framing, discovery, status. It does not touch timing,
// thresholds or laps - that is P1/P2. See docs/DAUGHTERBOARD_PROTOCOL.md.

#include <cstdint>
#include <mutex>

#include "link/frame.h"

struct SfLinkStatus {
  bool connected = false;      // a board has answered HELLO
  bool version_ok = false;     // its protocol version matches ours
  uint8_t proto = 0;
  uint8_t fw_major = 0, fw_minor = 0, fw_patch = 0;
  uint8_t seats_max = 0, seats_active = 0;
  uint8_t link_pair = sflink::LINK_PAIR_OTHER;
  uint8_t last_error = 0;      // last NAK/status code, 0 = none
  uint32_t last_rx_ms = 0;
  uint32_t frames_ok = 0, frames_bad = 0;
};

// Everything the UI needs, copied under one lock. Reading it field by field
// meant dozens of lock/unlock pairs per loop iteration and starved the RX
// task (task watchdog) on the S3.
struct SfLinkSnapshot {
  bool connected = false;
  bool version_ok = false;
  uint8_t fw_major = 0, fw_minor = 0, fw_patch = 0;
  uint8_t seats_active = 0, seats_max = 0;
  uint8_t link_pair = 0;
  uint8_t enter = 0, exit = 0;
  uint8_t level[8] = {};
  uint16_t laps[8] = {};
  uint8_t peak[8] = {};
  uint32_t pass_ms[8] = {};
  // Node-clock microseconds of the last PASS enter for each seat.
  // Lap durations come from these deltas: UART jitter cannot reach them.
  uint32_t pass_us[8] = {};
  uint16_t mhz[8] = {};
};

class SfLink {
 public:
  void begin();
  void poll();                 // call from the main loop, ~10 ms cadence

  void snapshot(SfLinkSnapshot& out) const;
  SfLinkStatus status() const; // copy, safe to call from any task

  bool sendHello();
  bool setSeats(const uint16_t* mhz, uint8_t count);
  bool setFrequency(uint8_t seat, uint16_t mhz);
  bool setThresholds(uint8_t seat, uint8_t enter, uint8_t exit);
  bool arm();
  bool disarm();
  bool timeSync(uint32_t host_us);

  // Per-seat telemetry from LEVELS/PASS. Safe to call from any task.
  uint8_t level(uint8_t seat) const;
  uint16_t laps(uint8_t seat) const;
  uint8_t peak(uint8_t seat) const;
  uint32_t lastPassMs(uint8_t seat) const;
  uint16_t seatMHz(uint8_t seat) const;
  uint8_t enterThreshold() const;
  uint8_t exitThreshold() const;

  // Text for a status line, e.g. "C5 2.1.3 / 8 seats / GPIO43-44".
  void describe(char* out, unsigned cap) const;

 private:
  static void rxTask(void* arg);
  void handleFrame(const sflink::Decoder& d);
  bool send(uint8_t type, const uint8_t* payload, uint8_t len);

  // recursive: handleFrame holds it while replying through send()
  mutable std::recursive_mutex mu_;
  SfLinkStatus st_;
  uint8_t seq_ = 0;
  uint32_t last_hello_ms_ = 0;
  bool started_ = false;

  // Latest per-seat telemetry. Written from the RX task, read from anywhere,
  // hence the same mutex as the status.
  uint8_t level_[8] = {};
  uint16_t laps_[8] = {};
  uint8_t peak_[8] = {};
  uint32_t pass_ms_[8] = {};
  uint32_t pass_us_[8] = {};
  uint16_t mhz_[8] = {};
  uint8_t enter_ = 0;
  uint8_t exit_ = 0;
};

namespace sflink_global {
// The single instance, so status surfaces (UI, web) need no plumbing.
SfLink* instance();
void setInstance(SfLink* link);
}  // namespace sflink_global
