#include "link/receiver_source.h"

#include "esp_timer.h"

#include "link/receiver_policy.h"
#include "platform/hal.h"
#include "config/config.h"
#include "platform/nvs_store.h"

namespace {
constexpr char kPrefKey[] = "rx_src";
ReceiverRouter* g_router = nullptr;

inline uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
}  // namespace

namespace receiver_global {
ReceiverRouter* instance() { return g_router; }
void setInstance(ReceiverRouter* r) { g_router = r; }
}  // namespace receiver_global

uint8_t loadSourcePref() {
  NvsStore prefs;
  if (!prefs.open("sfos", true)) return static_cast<uint8_t>(SourcePref::Auto);
  const uint8_t v = prefs.getUChar(kPrefKey, static_cast<uint8_t>(SourcePref::Auto));
  prefs.close();
  return v <= static_cast<uint8_t>(SourcePref::C5) ? v
                                                   : static_cast<uint8_t>(SourcePref::Auto);
}

bool saveSourcePref(uint8_t pref) {
  if (pref > static_cast<uint8_t>(SourcePref::C5)) return false;
  NvsStore prefs;
  if (!prefs.open("sfos", false)) return false;
  const bool ok = prefs.putUChar(kPrefKey, pref) != 0;
  prefs.close();
  return ok;
}

void ReceiverRouter::begin() {
  started_ms_ = now_ms();
  pref_ = loadSourcePref();
  receiver_global::setInstance(this);

#if (RECEIVER_CAPS & RECEIVER_C5_LINK)
  // Always start the link: even in SPI mode the probe costs nothing, and in C5
  // mode it is the only way the board becomes usable.
  link_.begin();
#endif

  // The rule lives in link/receiver_policy.h so the host suite can pin it: a
  // saved preference is forced (and applies on the next boot only), a board
  // with no C5 capability settles immediately, everything else probes.
  const uint8_t decided = rx::bootSource(pref_, RECEIVER_CAPS);
  if (decided != rx::kProbe) {
    settle(static_cast<ReceiverSource>(decided),
           pref_ != static_cast<uint8_t>(SourcePref::Auto) ? "forced by setting"
                                                           : "board supports only this path");
  }
}

void ReceiverRouter::settle(ReceiverSource src, const char* why) {
  active_ = src;
  settled_ = true;
  if (src == ReceiverSource::None) {
    log_fmt("receiver: none (%s) - no StarForge-compatible daughterboard \n"
                  "answered and no SPI pins configured", why);
  } else {
    log_fmt("receiver: %s, %u seat%s (%s)\n", name(), seatCount(),
             seatCount() == 1 ? "" : "s", why);
  }
}

void ReceiverRouter::poll() {
#if (RECEIVER_CAPS & RECEIVER_C5_LINK)
  link_.poll();
#endif

  rx::Poll p;
  p.caps = RECEIVER_CAPS;
  p.active = static_cast<uint8_t>(active_);
  p.settled = settled_;
  p.link_connected = link_.status().connected;
  p.promote_allowed = promote_allowed_;
  p.elapsed_ms = now_ms() - started_ms_;

  const uint8_t next = rx::pollSettle(p);
  if (next == rx::kStay) return;

  if (settled_) {
    // SPI fallback taken, then the daughterboard came up.
    settle(static_cast<ReceiverSource>(next), "answered late");
  } else if (next == rx::kSrcC5) {
    settle(ReceiverSource::C5Link, "answered HELLO");
  } else {
    settle(static_cast<ReceiverSource>(next), "no daughterboard answered");
  }
}

bool ReceiverRouter::setPref(uint8_t pref) {
  if (pref > static_cast<uint8_t>(SourcePref::C5)) return false;
  const bool ok = saveSourcePref(pref);
  if (ok) pref_ = pref;  // takes effect at the next boot, never mid-session
  return ok;
}

uint8_t ReceiverRouter::seatCount() const {
  if (active_ == ReceiverSource::C5Link) {
    const SfLinkStatus s = const_cast<ReceiverRouter*>(this)->link_.status();
    return s.seats_active ? s.seats_active : 1;
  }
  return active_ == ReceiverSource::SpiRx5808 ? 1 : 0;
}

bool ReceiverRouter::lost() const {
  return active_ == ReceiverSource::C5Link &&
         !const_cast<ReceiverRouter*>(this)->link_.status().connected;
}

const char* ReceiverRouter::name() const {
  switch (active_) {
    case ReceiverSource::C5Link: return "c5";
    case ReceiverSource::SpiRx5808: return "spi";
    default: return "none";
  }
}
