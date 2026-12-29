#pragma once
// StarForge C5 daughterboard link - UART driver and discovery.
//
// Auto-detects and speaks either:
//   - StarForge binary link (sflink, 0xA5 0x5A + CRC-16) for starforge-legacy
//   - FPVGate C5MK wire protocol (Q/P/G + 0xA5 'M' scan records) for C5MK nodes
//
// See docs/DAUGHTERBOARD_PROTOCOL.md.

#include <cstdint>
#include <mutex>

#include "config/limits.h"
#include "link/c5mk_proto.h"
#include "link/frame.h"

struct SfLinkStatus {
  static constexpr uint8_t TRANSPORT_NONE = 0;
  static constexpr uint8_t TRANSPORT_SFLINK = 1;
  static constexpr uint8_t TRANSPORT_C5MK = 2;

  bool connected = false;      // a board has answered HELLO or Q
  bool version_ok = false;     // its protocol version is supported
  uint8_t proto = 0;           // wire protocol version (1=sflink, 2/3=c5mk)
  uint8_t transport = TRANSPORT_NONE;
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
  uint8_t transport = SfLinkStatus::TRANSPORT_NONE;
  uint8_t fw_major = 0, fw_minor = 0, fw_patch = 0;
  uint8_t seats_active = 0, seats_max = 0;
  uint8_t link_pair = 0;
  // Counts node reboots that never broke the link. Its clock started over.
  uint8_t node_boots = 0;
  uint8_t enter = 0, exit = 0;
  uint8_t level[cfg::kMaxSeats] = {};
  uint16_t laps[cfg::kMaxSeats] = {};
  uint8_t peak[cfg::kMaxSeats] = {};
  uint32_t pass_ms[cfg::kMaxSeats] = {};
  // Node-clock microseconds of the last PASS enter/peak for each seat.
  // Lap durations come from these deltas: UART jitter cannot reach them.
  uint32_t pass_us[cfg::kMaxSeats] = {};
  uint16_t mhz[cfg::kMaxSeats] = {};
};

class SfLink {
 public:
  void begin();
  void poll();                 // call from the main loop, ~10 ms cadence

  void snapshot(SfLinkSnapshot& out) const;
  SfLinkStatus status() const; // copy, safe to call from any task

  bool sendHello();
  // How many of the eight seats the host is using (1..8, default 8). Seats
  // [0, n) are tuned and the rest are sent "off" (0), so the node stops
  // hopping them and its level report shrinks to what is in play.
  void setActiveSeatCount(uint8_t n);
  uint8_t activeSeatCount() const;
  // (Re)send the host's seat table to the node, masked to the active count:
  // remembered frequencies (Raceband defaults for unset seats) for the active
  // seats, 0 for the rest. Sent on every (re)connect, on a count change and
  // when the node forgets its table. False while no link is up.
  bool pushSeatTable();
  bool setFrequency(uint8_t seat, uint16_t mhz);
  bool setThresholds(uint8_t seat, uint8_t enter, uint8_t exit);
  // Race start / stop. The node times passes either way; ARM only tells it.
  bool arm() { return setArmed(true); }
  bool disarm() { return setArmed(false); }

  bool connected() const;
  uint16_t seatMHz(uint8_t seat) const;

 private:
  static void rxTask(void* arg);
  void handleFrame(const sflink::Decoder& d);
  void handleC5mkStatus(const c5mk::StatusMsg& msg);
  void handleC5mkScan(const c5mk::ScanRecord& rec);
  void handleC5mkSingle(const c5mk::SingleSample& sample);
  bool setArmed(bool on);
  bool isC5mk() const;
  bool send(uint8_t type, const uint8_t* payload, uint8_t len);
  bool sendRaw(const uint8_t* data, size_t len);
  bool sendC5mkQuery(bool leadingNewline);
  bool sendC5mkScanList(const uint16_t* mhz, uint8_t count);
  bool sendC5mkGain(uint8_t gain);

  // recursive: handleFrame holds it while replying through send()
  mutable std::recursive_mutex mu_;
  SfLinkStatus st_;
  uint8_t seq_ = 0;
  uint32_t last_hello_ms_ = 0;
  uint32_t last_c5mk_q_ms_ = 0;
  uint32_t c5mk_defer_until_ms_ = 0;
  bool c5mk_have_deferred_ = false;
  c5mk::StatusMsg c5mk_deferred_status_;
  bool started_ = false;

  // Latest per-seat telemetry. Written from the RX task, read from anywhere,
  // hence the same mutex as the status.
  uint8_t active_seats_ = cfg::kMaxSeats;   // host's pilot count, masks the table it sends
  uint8_t level_[cfg::kMaxSeats] = {};
  uint16_t laps_[cfg::kMaxSeats] = {};
  uint8_t peak_[cfg::kMaxSeats] = {};
  uint32_t pass_ms_[cfg::kMaxSeats] = {};
  uint32_t pass_us_[cfg::kMaxSeats] = {};
  uint16_t mhz_[cfg::kMaxSeats] = {};
  uint8_t enter_ = 0;
  uint8_t exit_ = 0;

  // C5MK protocol state (members, not rxTask stack, so task stack stays small).
  sflink::Decoder sf_decoder_;
  c5mk::Decoder c5mk_decoder_;
  c5mk::SeatSmoother c5mk_smoothers_[cfg::kMaxSeats];
  c5mk::SeatPassDetector c5mk_detectors_[cfg::kMaxSeats];
  uint8_t c5mk_want_mask_ = 0;
  bool c5mk_awaiting_scan_ack_ = false;
  bool c5mk_scan_dirty_ = false;
  uint8_t node_boots_ = 0;
  bool c5mk_gain_dirty_ = false;
  uint32_t c5mk_last_p_ms_ = 0;
  uint8_t c5mk_target_gain_ = c5mk::kDefaultGain;
};

namespace sflink_global {
// The single instance, so status surfaces (UI, web) need no plumbing.
SfLink* instance();
void setInstance(SfLink* link);
}  // namespace sflink_global
