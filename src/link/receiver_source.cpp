#include "link/receiver_source.h"

#include "esp_timer.h"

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

  switch (static_cast<SourcePref>(pref_)) {
    case SourcePref::C5:
      settle(ReceiverSource::C5Link, "forced by setting");
      return;
    case SourcePref::Spi:
      settle(ReceiverSource::SpiRx5808, "forced by setting");
      return;
    case SourcePref::Auto:
    default:
      break;
  }

#if !(RECEIVER_CAPS & RECEIVER_C5_LINK)
  // Single-source board: nothing to probe.
  settle((RECEIVER_CAPS & RECEIVER_SPI_RX5808) ? ReceiverSource::SpiRx5808
                                              : ReceiverSource::None,
         "board supports only this path");
#endif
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

  if (settled_) {
#if (RECEIVER_CAPS & RECEIVER_C5_LINK)
    // Fallback taken, then the daughterboard came up: promote while the timer
    // has nothing to lose.
    if (active_ == ReceiverSource::SpiRx5808 && promote_allowed_ &&
        link_.status().connected) {
      settle(ReceiverSource::C5Link, "answered late");
    }
#endif
    return;
  }
  if (now_ms() - started_ms_ < PROBE_WINDOW_MS) return;

  // Probe window closed: decide once.
#if (RECEIVER_CAPS & RECEIVER_C5_LINK)
  if (link_.status().connected) {
    settle(ReceiverSource::C5Link, "answered HELLO");
    return;
  }
#endif
#if (RECEIVER_CAPS & RECEIVER_SPI_RX5808)
  settle(ReceiverSource::SpiRx5808, "no daughterboard answered");
#else
  settle(ReceiverSource::None, "no daughterboard answered");
#endif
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
