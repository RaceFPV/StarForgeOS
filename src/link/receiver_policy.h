// The receiver router's decision, without the router.
//
// ReceiverRouter (receiver_source.cpp) owns the SfLink, the NVS preference and
// the clock; what it *decides* used to be an if-else chain reachable only with
// a board attached. Same rules, as pure functions:
//
//   - a saved preference wins at boot and is never consulted again (it takes
//     effect on the next boot, never mid-session);
//   - a board with no C5 capability settles immediately: an RX5808 on SPI
//     cannot answer a probe, so it is inferred from the pins;
//   - otherwise the probe window runs once and closes on the first answer or
//     on the SPI fallback;
//   - after it settles the source never changes on its own, with one exception:
//     SPI -> C5 while nothing has been timed. Session withdraws that permission
//     the moment a race is armed or a lap exists.
#pragma once

#include <cstdint>

namespace rx {

// Values match ReceiverSource / SourcePref in link/receiver_source.h.
constexpr uint8_t kSrcNone = 0;
constexpr uint8_t kSrcSpi = 1;
constexpr uint8_t kSrcC5 = 2;

constexpr uint8_t kPrefAuto = 0;
constexpr uint8_t kPrefSpi = 1;
constexpr uint8_t kPrefC5 = 2;

constexpr uint32_t kCapSpi = 1u << 0;
constexpr uint32_t kCapC5 = 1u << 1;

constexpr uint32_t kProbeWindowMs = 1500;
constexpr uint8_t kStay = 0xFF;   // pollSettle(): leave the router alone
constexpr uint8_t kProbe = 0xFF;  // bootSource(): leave the probe running

// begin(): the source to settle on straight away, or kProbe to wait.
inline uint8_t bootSource(uint8_t pref, uint32_t caps) {
  if (pref == kPrefC5) return kSrcC5;
  if (pref == kPrefSpi) return kSrcSpi;
  if (!(caps & kCapC5)) return (caps & kCapSpi) ? kSrcSpi : kSrcNone;
  return kProbe;
}

struct Poll {
  uint32_t caps = kCapSpi;
  uint8_t active = kSrcNone;
  bool settled = false;
  bool link_connected = false;
  bool promote_allowed = true;
  uint32_t elapsed_ms = 0;
};

// poll(): the source to settle on now, or kStay.
inline uint8_t pollSettle(const Poll& p) {
  if (p.settled) {
    // A fallback taken, then the daughterboard came up: promote only while the
    // timer has nothing to lose.
    if (p.active == kSrcSpi && p.promote_allowed && p.link_connected) return kSrcC5;
    return kStay;
  }
  if (p.elapsed_ms < kProbeWindowMs) return kStay;
  if (p.link_connected) return kSrcC5;
  return (p.caps & kCapSpi) ? kSrcSpi : kSrcNone;
}

}  // namespace rx
