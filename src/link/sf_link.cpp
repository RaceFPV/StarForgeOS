#include "link/sf_link.h"

#include "config/bands.h"

#include <cstdio>
#include <cstring>
#include <mutex>

#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "platform/hal.h"
#include "config/config.h"

namespace {
constexpr uart_port_t LINK_PORT = UART_NUM_1;
// 4 KB RX ring holds ~95 ms of 1 kHz 8-seat C5MK binary scan records (42 B/ms)
// across flash/NVS stalls.
constexpr int LINK_RX_BUF = 4096;
constexpr uint32_t HELLO_INTERVAL_MS = 500;
constexpr uint32_t C5MK_PROBE_OFFSET_MS = 250;
constexpr uint32_t HEARTBEAT_MS = 2000;
constexpr uint32_t C5MK_HEARTBEAT_MS = 1000;
constexpr uint32_t C5MK_P_RETRY_MS = 350;
constexpr uint32_t C5MK_SF_DEFER_MS = 150;
constexpr uint32_t LOSS_TIMEOUT_MS = 3000;

// Raceband R1..R8, from config/bands.h.
const uint16_t* const kDefaultFreqs = sf::kBandTable[sf::kBandR];

SfLink* g_link = nullptr;

inline uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

}  // namespace

namespace sflink_global {
SfLink* instance() { return g_link; }
void setInstance(SfLink* link) { g_link = link; }
}  // namespace sflink_global

void SfLink::begin() {
  if (started_) return;
  started_ = true;
  sflink_global::setInstance(this);

  for (uint8_t i = 0; i < 8; ++i) {
    c5mk_smoothers_[i].reset();
    c5mk_detectors_[i].reset(true);
  }

  uart_config_t cfg = {};
  cfg.baud_rate = C5_LINK_BAUD;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;

  esp_err_t err = uart_driver_install(LINK_PORT, LINK_RX_BUF, 0, 0, nullptr, 0);
  if (err != ESP_OK) {
    log_fmt("uart_driver_install failed: %s\n", esp_err_to_name(err));
    return;
  }
  uart_param_config(LINK_PORT, &cfg);
  uart_set_pin(LINK_PORT, C5_LINK_TX_PIN, C5_LINK_RX_PIN, UART_PIN_NO_CHANGE,
               UART_PIN_NO_CHANGE);

  const uint32_t now = now_ms();
  // Fire HELLO immediately on first poll, and stagger Q*51 by 250 ms so a
  // StarForge node answers HELLO before Q arrives.
  last_hello_ms_ = now - HELLO_INTERVAL_MS;
  last_c5mk_q_ms_ = now - (HELLO_INTERVAL_MS - C5MK_PROBE_OFFSET_MS);

  xTaskCreate(rxTask, "c5link_rx", 4096, this, 5, nullptr);
  log_fmt("link up: TX=%d RX=%d %d baud\n", C5_LINK_TX_PIN, C5_LINK_RX_PIN,
           C5_LINK_BAUD);
}

void SfLink::poll() {
  const uint32_t now = now_ms();

  bool connected;
  uint8_t transport;
  uint32_t last_rx;
  bool scan_dirty = false;
  bool gain_dirty = false;
  bool retry_p = false;
  bool adopt_deferred = false;
  c5mk::StatusMsg deferred_msg;
  uint16_t table[8] = {};
  uint8_t active = 8;
  uint8_t target_gain = c5mk::kDefaultGain;

  {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    connected = st_.connected;
    transport = st_.transport;
    last_rx = st_.last_rx_ms;
    if (!connected && c5mk_have_deferred_ &&
        static_cast<int32_t>(now - c5mk_defer_until_ms_) >= 0) {
      adopt_deferred = true;
      deferred_msg = c5mk_deferred_status_;
      c5mk_have_deferred_ = false;
    }
    if (connected && transport == SfLinkStatus::TRANSPORT_C5MK) {
      scan_dirty = c5mk_scan_dirty_;
      gain_dirty = c5mk_gain_dirty_;
      retry_p = c5mk_awaiting_scan_ack_ &&
                (now - c5mk_last_p_ms_ >= C5MK_P_RETRY_MS);
      if (scan_dirty || retry_p) {
        for (uint8_t i = 0; i < 8; ++i) {
          table[i] = mhz_[i] ? mhz_[i] : kDefaultFreqs[i];
        }
        active = active_seats_;
        c5mk_scan_dirty_ = false;
      }
      if (gain_dirty) {
        target_gain = c5mk_target_gain_;
        c5mk_gain_dirty_ = false;
      }
    }
  }

  if (adopt_deferred) {
    // A sf-* node answered Q but did not upgrade to sflink within 150 ms;
    // adopt it over the C5MK protocol anyway.
    handleC5mkStatus(deferred_msg);
    return;
  }

  if (!connected) {
    if (now - last_hello_ms_ >= HELLO_INTERVAL_MS) {
      last_hello_ms_ = now;
      sendHello();
    }
    if (now - last_c5mk_q_ms_ >= HELLO_INTERVAL_MS) {
      last_c5mk_q_ms_ = now;
      // Prefix '\n' so a stock C5MK node flushes the preceding binary HELLO
      // bytes out of its line buffer before parsing Q*51.
      sendC5mkQuery(true);
    }
    return;
  }

  if (transport == SfLinkStatus::TRANSPORT_SFLINK) {
    // Heartbeat, not just discovery: the node re-probes after a silence timeout,
    // and a connected host otherwise sends nothing at all.
    if (now - last_hello_ms_ >= HEARTBEAT_MS) {
      last_hello_ms_ = now;
      sendHello();
    }
  } else if (transport == SfLinkStatus::TRANSPORT_C5MK) {
    if (gain_dirty) {
      sendC5mkGain(target_gain);
    }
    if (scan_dirty || retry_p) {
      sendC5mkScanList(table, active);
    }
    if (now - last_c5mk_q_ms_ >= C5MK_HEARTBEAT_MS) {
      last_c5mk_q_ms_ = now;
      sendC5mkQuery(false);
    }
  }

  if (now - last_rx > LOSS_TIMEOUT_MS) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (st_.connected) {
      st_.connected = false;
      st_.transport = SfLinkStatus::TRANSPORT_NONE;
      c5mk_awaiting_scan_ack_ = false;
      c5mk_scan_dirty_ = false;
      c5mk_gain_dirty_ = false;
      c5mk_have_deferred_ = false;
      for (uint8_t i = 0; i < 8; ++i) level_[i] = 1;
      log_fmt("daughterboard lost (%u ms without a frame)\n", now - last_rx);
    }
  }
}

SfLinkStatus SfLink::status() const {
  std::lock_guard<std::recursive_mutex> lock(mu_);
  return st_;
}

bool SfLink::sendRaw(const uint8_t* data, size_t len) {
  if (!data || len == 0) return false;
  const int written = uart_write_bytes(LINK_PORT, data, len);
  return written == static_cast<int>(len);
}

bool SfLink::send(uint8_t type, const uint8_t* payload, uint8_t len) {
  uint8_t frame[sflink::MAX_FRAME];

  // Only the sequence counter needs the lock. Holding mu_ across
  // uart_write_bytes() stalls every reader (Session, poll, the web) whenever the
  // TX ring is full - which is exactly when a status call wants the lock too.
  uint8_t seq;
  {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    seq = seq_++;
  }

  const size_t n = sflink::encode(type, seq, payload, len, frame, sizeof(frame));
  if (!n) return false;
  return sendRaw(frame, n);
}

bool SfLink::sendC5mkQuery(bool leadingNewline) {
  char buf[16];
  const size_t n = c5mk::encodeQuery(buf, sizeof(buf), leadingNewline);
  return n > 0 && sendRaw(reinterpret_cast<const uint8_t*>(buf), n);
}

bool SfLink::sendC5mkGain(uint8_t gain) {
  char buf[24];
  const size_t n = c5mk::encodeGain(gain, buf, sizeof(buf));
  return n > 0 && sendRaw(reinterpret_cast<const uint8_t*>(buf), n);
}

bool SfLink::sendC5mkScanList(const uint16_t* mhz, uint8_t count) {
  if (!mhz || count == 0 || count > 8) return false;
  uint16_t full[8] = {};
  uint8_t mask = 0;
  for (uint8_t i = 0; i < count; ++i) {
    full[i] = mhz[i];
    if (full[i] != 0) mask |= static_cast<uint8_t>(1u << i);
  }
  char buf[80];
  const size_t n = c5mk::encodeScanList(full, 8, buf, sizeof(buf));
  if (n == 0) return false;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    // Only the active slots are ours to rewrite: seats past the count keep
    // their remembered frequency for when the count grows again.
    for (uint8_t i = 0; i < count; ++i) {
      if (mhz_[i] != full[i]) {
        mhz_[i] = full[i];
        c5mk_smoothers_[i].reset();
        c5mk_detectors_[i].reset(true);
      }
    }
    c5mk_want_mask_ = mask;
    c5mk_awaiting_scan_ack_ = (mask != 0);
    c5mk_last_p_ms_ = now_ms();
    st_.seats_active = mask ? c5mk::popcount8(mask) : 8;
  }
  return sendRaw(reinterpret_cast<const uint8_t*>(buf), n);
}

bool SfLink::sendHello() { return send(sflink::T_HELLO, nullptr, 0); }

void SfLink::setActiveSeatCount(uint8_t n) {
  if (n < 1) n = 1;
  if (n > 8) n = 8;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  active_seats_ = n;
}

uint8_t SfLink::activeSeatCount() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return active_seats_;
}

bool SfLink::pushSeatTable() {
  uint16_t table[8];
  uint8_t active;
  uint8_t transport;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (!st_.connected) return false;
    active = active_seats_;
    transport = st_.transport;
    // Active seats get their remembered frequency (Raceband default when it
    // was never set); the unused tail goes out as 0, which the node treats as
    // "off" - its sampler skips a seat with no frequency without hopping to it.
    for (uint8_t i = 0; i < 8; ++i) {
      if (i >= active) {
        table[i] = 0;
      } else {
        if (!mhz_[i]) mhz_[i] = kDefaultFreqs[i];
        table[i] = mhz_[i];
      }
    }
  }

  if (transport == SfLinkStatus::TRANSPORT_C5MK) {
    return sendC5mkScanList(table, active);
  }

  // sflink: two frames. A SET_SEATS with count N only programs seats 0..N-1
  // and leaves the rest as they were, so first send the whole board with the
  // tail off (0 disables a seat and stops the sampler hopping it), then tell
  // the node N seats are in play - its level report and HELLO_ACK stop
  // advertising the disabled tail as well.
  uint8_t p[1 + 8 * 2];
  uint8_t len = sflink::setSeatsPayload(p, sizeof(p), table, 8);
  bool ok = len && send(sflink::T_SET_SEATS, p, len);
  if (active < 8) {
    len = sflink::setSeatsPayload(p, sizeof(p), table, active);
    ok = (len && send(sflink::T_SET_SEATS, p, len)) || ok;
  }
  return ok;
}

bool SfLink::setFrequency(uint8_t seat, uint16_t mhz) {
  if (seat >= 8) return false;

  uint8_t transport;
  uint8_t active = 8;
  uint16_t table[8] = {};
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    transport = st_.transport;
    if (transport == SfLinkStatus::TRANSPORT_C5MK) {
      for (uint8_t i = 0; i < 8; ++i) {
        table[i] = mhz_[i] ? mhz_[i] : kDefaultFreqs[i];
      }
      table[seat] = mhz;
      active = active_seats_;
    }
  }
  if (transport == SfLinkStatus::TRANSPORT_C5MK) {
    // A C5MK retune rewrites the whole scan list; keep the pilot-count mask so
    // it does not switch the unused seats back on.
    return sendC5mkScanList(table, active);
  }

  uint8_t p[3];
  const uint8_t len = sflink::setFreqPayload(p, sizeof(p), seat, mhz);
  const bool ok = len && send(sflink::T_SET_FREQ, p, len);
  // mhz_[] is what the snapshot and /api/status read. Without this the host
  // kept reporting the frequency from the last SET_SEATS, so a retune looked
  // like it had been ignored even when the node applied it.
  if (ok) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    mhz_[seat] = mhz;
  }
  return ok;
}

bool SfLink::setThresholds(uint8_t seat, uint8_t enter, uint8_t exit) {
  uint8_t transport;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    transport = st_.transport;
    if (seat == 0) {
      enter_ = enter;
      exit_ = exit;
    }
    if (seat < 8) {
      c5mk_detectors_[seat].setThresholds(enter, exit);
    }
  }
  if (transport == SfLinkStatus::TRANSPORT_C5MK) {
    return true;  // host-side pass detection uses the thresholds directly
  }
  // send() is called after the scope above closes.
  uint8_t p[3];
  const uint8_t len = sflink::setThresholdsPayload(p, sizeof(p), seat, enter, exit);
  return len && send(sflink::T_SET_THRESHOLDS, p, len);
}

bool SfLink::arm() {
  uint8_t transport;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    transport = st_.transport;
    if (transport == SfLinkStatus::TRANSPORT_C5MK) {
      for (uint8_t i = 0; i < 8; ++i) c5mk_detectors_[i].clearCrossing();
    }
  }
  if (transport == SfLinkStatus::TRANSPORT_C5MK) return true;
  return send(sflink::T_ARM, nullptr, 0);
}

bool SfLink::disarm() {
  uint8_t transport;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    transport = st_.transport;
    if (transport == SfLinkStatus::TRANSPORT_C5MK) {
      for (uint8_t i = 0; i < 8; ++i) c5mk_detectors_[i].clearCrossing();
    }
  }
  if (transport == SfLinkStatus::TRANSPORT_C5MK) return true;
  return send(sflink::T_DISARM, nullptr, 0);
}

bool SfLink::timeSync(uint32_t host_us) {
  uint8_t transport;
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    transport = st_.transport;
  }
  if (transport == SfLinkStatus::TRANSPORT_C5MK) return true;
  uint8_t p[4];
  const uint8_t len = sflink::timeSyncPayload(p, sizeof(p), host_us);
  return len && send(sflink::T_TIME_SYNC, p, len);
}

void SfLink::describe(char* out, unsigned cap) const {
  const SfLinkStatus s = status();
  if (!out || !cap) return;
  if (!s.connected) {
    std::snprintf(out, cap, "RF board: not found");
    return;
  }
  const char* pair = (s.link_pair == sflink::LINK_PAIR_STANDARD) ? "GPIO11-12"
                     : (s.link_pair == sflink::LINK_PAIR_LEGACY) ? "GPIO23-24"
                                                                 : "GPIO4-5";
  const char* proto = (s.transport == SfLinkStatus::TRANSPORT_C5MK) ? " c5mk" : "";
  std::snprintf(out, cap, "RF board: C5 %u.%u.%u%s / %u seats / %s", s.fw_major,
                s.fw_minor, s.fw_patch, proto, s.seats_active, pair);
}

void SfLink::rxTask(void* arg) {
  auto* self = static_cast<SfLink*>(arg);
  uint8_t buf[256];

  for (;;) {
    const int n = uart_read_bytes(LINK_PORT, buf, sizeof(buf), pdMS_TO_TICKS(20));
    if (n <= 0) continue;
    for (int i = 0; i < n; ++i) {
      if (self->sf_decoder_.push(buf[i])) {
        self->handleFrame(self->sf_decoder_);
      }
      const c5mk::Decoder::Event ev = self->c5mk_decoder_.feed(buf[i]);
      if (ev == c5mk::Decoder::Event::Status) {
        self->handleC5mkStatus(self->c5mk_decoder_.status());
      } else if (ev == c5mk::Decoder::Event::Scan) {
        self->handleC5mkScan(self->c5mk_decoder_.scan());
      } else if (ev == c5mk::Decoder::Event::Single) {
        self->handleC5mkSingle(self->c5mk_decoder_.single());
      }
    }
  }
}

void SfLink::handleFrame(const sflink::Decoder& d) {
  const uint8_t* p = d.payload();
  const uint8_t n = d.len();
  bool became_connected = false;

  {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    st_.last_rx_ms = now_ms();

    switch (d.type()) {
      case sflink::T_HELLO_ACK: {
        sflink::HelloAck ack;
        if (!sflink::decodeHelloAck(p, n, &ack)) { st_.frames_bad++; return; }
        const bool was = st_.connected && st_.transport == SfLinkStatus::TRANSPORT_SFLINK;
        st_.proto = ack.proto;
        st_.fw_major = ack.fw_major;
        st_.fw_minor = ack.fw_minor;
        st_.fw_patch = ack.fw_patch;
        st_.seats_max = ack.seats_max;
        st_.seats_active = ack.seats_active;
        st_.link_pair = ack.link;
        st_.version_ok = (ack.proto == sflink::PROTO_VER);
        st_.connected = st_.version_ok;
        if (st_.connected) {
          st_.transport = SfLinkStatus::TRANSPORT_SFLINK;
          c5mk_have_deferred_ = false;
        }
        st_.frames_ok++;
        became_connected = st_.connected && !was;
        break;
      }
      case sflink::T_NAK:
        if (n >= 1) st_.last_error = p[0];
        st_.frames_ok++;
        break;
      case sflink::T_STATUS:
        if (n >= 2) st_.last_error = p[1];
        st_.frames_ok++;
        break;
      case sflink::T_LEVELS: {
        // {count, (seat, rssi)*count}; mu_ is held by handleFrame's outer lock.
        if (sflink::decodeLevels(p, n, level_) < 0) { st_.frames_bad++; return; }
        st_.frames_ok++;
        break;
      }
      case sflink::T_PASS: {
        // {seat, flags, enter_us(4), exit_us(4), peak}. enter_us is the node's
        // own clock, which is what lap timing must use; mu_ is held already.
        sflink::Pass pass;
        if (!sflink::decodePass(p, n, &pass)) { st_.frames_bad++; return; }
        laps_[pass.seat]++;
        peak_[pass.seat] = pass.peak;
        pass_ms_[pass.seat] = now_ms();
        pass_us_[pass.seat] = pass.enter_us;
        st_.frames_ok++;
        break;
      }
      default:
        st_.frames_ok++;
        break;
    }
  }

  if (became_connected) {
    const SfLinkStatus s = status();
    if (!s.version_ok) {
      log_fmt("protocol mismatch: node speaks v%u, host speaks v%u\n", s.proto,
               sflink::PROTO_VER);
      return;
    }
    log_fmt("daughterboard up: C5 %u.%u.%u, %u/%u seats, link_pair=%u\n",
             s.fw_major, s.fw_minor, s.fw_patch, s.seats_active, s.seats_max,
             s.link_pair);
    // Re-send the host's own table (masked to the pilot count), not the
    // defaults: a reconnect must not move pilots off the channels the race
    // director set, and must not switch the unused seats back on.
    pushSeatTable();
  }
}

void SfLink::handleC5mkStatus(const c5mk::StatusMsg& msg) {
  bool became_connected = false;
  bool send_upgrade_hello = false;
  const uint32_t now = now_ms();

  {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    // Already locked onto native sflink - ignore stray ASCII status lines.
    if (st_.connected && st_.transport == SfLinkStatus::TRANSPORT_SFLINK) return;

    // If a starforge-legacy board (board "sf-*") happened to answer Q before
    // HELLO during initial pin-pair probing, send an immediate HELLO so it
    // upgrades to native sflink rather than locking into C5MK mode.
    if (!st_.connected && c5mk::isStarForgeBoard(msg.board) && !c5mk_have_deferred_) {
      c5mk_have_deferred_ = true;
      c5mk_deferred_status_ = msg;
      c5mk_defer_until_ms_ = now + C5MK_SF_DEFER_MS;
      send_upgrade_hello = true;
    } else {
      const bool was = st_.connected && st_.transport == SfLinkStatus::TRANSPORT_C5MK;
      st_.last_rx_ms = now;
      st_.frames_ok++;
      st_.proto = msg.firmware;
      st_.version_ok = (msg.firmware >= 2);
      st_.connected = st_.version_ok;
      if (st_.connected) {
        st_.transport = SfLinkStatus::TRANSPORT_C5MK;
        c5mk::parseSemver(msg.version, &st_.fw_major, &st_.fw_minor, &st_.fw_patch);
        st_.seats_max = c5mk::kMaxSlots;
        if (!was) {
          // C5MK boots with 0 programmed slots until P arrives; report 8 seats
          // immediately so ReceiverRouter/Session brings up the full 8-seat grid.
          st_.seats_active = c5mk_want_mask_ ? c5mk::popcount8(c5mk_want_mask_) : 8;
          for (uint8_t i = 0; i < 8; ++i) {
            c5mk_smoothers_[i].reset();
            c5mk_detectors_[i].reset(true);
            if (enter_ != 0) c5mk_detectors_[i].setThresholds(enter_, exit_);
          }
        }
        st_.link_pair = c5mk::inferLinkPair(msg.board);
        became_connected = !was;

        if (std::strcmp(msg.state, "SCAN") == 0) {
          c5mk_awaiting_scan_ack_ = false;
        } else if (was && std::strcmp(msg.state, "ERR_FREQ") == 0 &&
                   c5mk_want_mask_ != 0 && !c5mk_awaiting_scan_ack_) {
          // C5MK rebooted mid-session and cleared its scan list - re-push P.
          c5mk_scan_dirty_ = true;
        }
        if (msg.gain >= 0 && msg.gain != c5mk_target_gain_) {
          c5mk_gain_dirty_ = true;
        }
      }
    }
  }

  if (send_upgrade_hello) {
    sendHello();
    return;
  }

  if (became_connected) {
    const SfLinkStatus s = status();
    log_fmt("daughterboard up: C5 %u.%u.%u (c5mk), %u/%u seats, link_pair=%u\n",
            s.fw_major, s.fw_minor, s.fw_patch, s.seats_active, s.seats_max,
            s.link_pair);
    sendC5mkGain(c5mk_target_gain_);
    pushSeatTable();
  }
}

void SfLink::handleC5mkScan(const c5mk::ScanRecord& rec) {
  const uint32_t now = now_ms();
  std::lock_guard<std::recursive_mutex> lock(mu_);
  if (!st_.connected || st_.transport != SfLinkStatus::TRANSPORT_C5MK) return;

  st_.last_rx_ms = now;
  st_.frames_ok++;

  // Drop stale records from before our latest P command took effect.
  if (c5mk_awaiting_scan_ack_) return;
  if (c5mk_want_mask_ != 0 && rec.mask != c5mk_want_mask_) return;

  st_.seats_active = rec.mask ? c5mk::popcount8(rec.mask) : 8;

  for (uint8_t i = 0; i < 8; ++i) {
    if (!(rec.mask & (1u << i))) {
      level_[i] = 1;
      continue;
    }
    if (rec.value[i] & c5mk::kSampleFailedBit) continue;

    const uint16_t raw10 = rec.value[i] & c5mk::kSampleValueMask;
    const uint32_t sampleUs = rec.t0_us + rec.dt_us[i];
    const uint8_t rssi8 = c5mk_smoothers_[i].push(raw10, sampleUs);
    level_[i] = rssi8;

    c5mk::SeatPassDetector::Pass pass;
    if (c5mk_detectors_[i].update(rssi8, sampleUs, &pass)) {
      laps_[i]++;
      peak_[i] = pass.peak;
      pass_ms_[i] = now;
      pass_us_[i] = pass.peak_us;
    }
  }
}

void SfLink::handleC5mkSingle(const c5mk::SingleSample& sample) {
  const uint32_t now = now_ms();
  const uint32_t nowUs = static_cast<uint32_t>(esp_timer_get_time());
  std::lock_guard<std::recursive_mutex> lock(mu_);
  if (!st_.connected || st_.transport != SfLinkStatus::TRANSPORT_C5MK) return;
  st_.last_rx_ms = now;
  st_.frames_ok++;
  const uint8_t rssi8 = c5mk_smoothers_[0].push(sample.rssi10, nowUs);
  level_[0] = rssi8;
  c5mk::SeatPassDetector::Pass pass;
  if (c5mk_detectors_[0].update(rssi8, nowUs, &pass)) {
    laps_[0]++;
    peak_[0] = pass.peak;
    pass_ms_[0] = now;
    pass_us_[0] = pass.peak_us;
  }
}

uint8_t SfLink::level(uint8_t seat) const {
  if (seat >= 8) return 0;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return level_[seat];
}

uint16_t SfLink::laps(uint8_t seat) const {
  if (seat >= 8) return 0;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return laps_[seat];
}

uint8_t SfLink::peak(uint8_t seat) const {
  if (seat >= 8) return 0;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return peak_[seat];
}

uint32_t SfLink::lastPassMs(uint8_t seat) const {
  if (seat >= 8) return 0;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return pass_ms_[seat];
}

uint16_t SfLink::seatMHz(uint8_t seat) const {
  if (seat >= 8) return 0;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return mhz_[seat];
}

uint8_t SfLink::enterThreshold() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return enter_;
}

uint8_t SfLink::exitThreshold() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return exit_;
}

void SfLink::snapshot(SfLinkSnapshot& out) const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  out.connected = st_.connected;
  out.version_ok = st_.version_ok;
  out.transport = st_.transport;
  out.fw_major = st_.fw_major;
  out.fw_minor = st_.fw_minor;
  out.fw_patch = st_.fw_patch;
  out.seats_active = st_.seats_active;
  out.seats_max = st_.seats_max;
  out.link_pair = st_.link_pair;
  out.enter = enter_;
  out.exit = exit_;
  for (uint8_t i = 0; i < 8; ++i) {
    out.level[i] = level_[i];
    out.laps[i] = laps_[i];
    out.peak[i] = peak_[i];
    out.pass_ms[i] = pass_ms_[i];
    out.pass_us[i] = pass_us_[i];
    out.mhz[i] = mhz_[i];
  }
}
