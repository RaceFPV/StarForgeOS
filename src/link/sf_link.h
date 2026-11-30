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

class SfLink {
 public:
  void begin();
  void poll();                 // call from the main loop, ~10 ms cadence

  SfLinkStatus status() const; // copy, safe to call from any task

  bool sendHello();
  bool setSeats(const uint16_t* mhz, uint8_t count);
  bool setFrequency(uint8_t seat, uint16_t mhz);
  bool setThresholds(uint8_t seat, uint8_t enter, uint8_t exit);
  bool arm();
  bool disarm();
  bool timeSync(uint32_t host_us);

  // Text for a status line, e.g. "C5 2.1.3 / 8 seats / GPIO43-44".
  void describe(char* out, unsigned cap) const;

 private:
  static void rxTask(void* arg);
  void handleFrame(const sflink::Decoder& d);
  bool send(uint8_t type, const uint8_t* payload, uint8_t len);

  mutable std::mutex mu_;
  SfLinkStatus st_;
  uint8_t seq_ = 0;
  uint32_t last_hello_ms_ = 0;
  bool started_ = false;
};

namespace sflink_global {
// The single instance, so status surfaces (UI, web) need no plumbing.
SfLink* instance();
void setInstance(SfLink* link);
}  // namespace sflink_global
