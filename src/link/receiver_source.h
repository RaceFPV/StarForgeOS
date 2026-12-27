#pragma once
// Which receiver this build is actually using.
//
// Two paths exist and they are not symmetric:
//   - the C5 daughterboard is *detectable*: it answers HELLO, so it can be probed;
//   - an RX5808 on SPI is not reliably detectable, so it is never probed - it is
//     inferred from the board declaring those pins.
//
// Default is Auto: probe, settle once, never re-decide on its own. A persisted
// override exists because the probe cannot tell "nothing connected" from
// "connected but flashed with firmware that does not speak this protocol" - and
// because a user may deliberately want the other path.

#include <cstdint>

#include "link/sf_link.h"

enum class ReceiverSource : uint8_t {
  None = 0,
  SpiRx5808 = 1,
  C5Link = 2,
};

// Persisted user preference (NVS key "rx_src").
enum class SourcePref : uint8_t {
  Auto = 0,
  Spi = 1,
  C5 = 2,
};

uint8_t loadSourcePref();              // SourcePref, defaults to Auto
bool saveSourcePref(uint8_t pref);

class ReceiverRouter {
 public:
  void begin();
  void poll();

  ReceiverSource active() const { return active_; }
  bool settled() const { return settled_; }

  // Seats the active source provides: 1 for SPI, 1..8 for the C5.
  uint8_t seatCount() const;

  // True when the active source is the link and it has stopped answering.
  bool lost() const;

  const char* name() const;  // "c5", "spi", "none"

  // Preference; persisted and applied on the next begin() (never mid-session).
  uint8_t pref() const { return pref_; }
  bool setPref(uint8_t pref);

  // A daughterboard that answers after the probe window must not leave the
  // board on a dead RX5808 for the rest of the boot. Promotion to the link is
  // allowed only while nothing has been timed; Session clears this the moment a
  // race is armed or a lap exists.
  void setPromotionAllowed(bool allow) { promote_allowed_ = allow; }

  SfLink* link() { return &link_; }

 private:
  // The probe window (1500 ms) is rx::kProbeWindowMs in link/receiver_policy.h.

  void settle(ReceiverSource src, const char* why);

  SfLink link_;
  ReceiverSource active_ = ReceiverSource::None;
  uint8_t pref_ = static_cast<uint8_t>(SourcePref::Auto);
  bool settled_ = false;
  bool promote_allowed_ = true;
  uint32_t started_ms_ = 0;
};

namespace receiver_global {
ReceiverRouter* instance();
void setInstance(ReceiverRouter* r);
}  // namespace receiver_global
