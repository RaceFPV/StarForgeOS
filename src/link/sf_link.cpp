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
constexpr int LINK_RX_BUF = 1024;
constexpr uint32_t HELLO_INTERVAL_MS = 500;
constexpr uint32_t LOSS_TIMEOUT_MS = 3000;

// Raceband R1-R8, used only to exercise SET_SEATS during bring-up.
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

  xTaskCreate(rxTask, "c5link_rx", 4096, this, 5, nullptr);
  log_fmt("link up: TX=%d RX=%d %d baud\n", C5_LINK_TX_PIN, C5_LINK_RX_PIN,
           C5_LINK_BAUD);
}

namespace { constexpr uint32_t HEARTBEAT_MS = 2000; }

void SfLink::poll() {
  const uint32_t now = now_ms();

  bool connected;
  uint32_t last_rx;
  {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    connected = st_.connected;
    last_rx = st_.last_rx_ms;
  }

  // Heartbeat, not just discovery: the node re-probes after a silence timeout,
  // and a connected host otherwise sends nothing at all - which looked exactly
  // like a dead link and made both ends flap every few seconds.
  {
    const uint32_t period = connected ? HEARTBEAT_MS : HELLO_INTERVAL_MS;
    if (now - last_hello_ms_ >= period) {
      last_hello_ms_ = now;
      sendHello();
    }
  }

  if (!connected) return;

  if (now - last_rx > LOSS_TIMEOUT_MS) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (st_.connected) {
      st_.connected = false;
      log_fmt("daughterboard lost (%u ms without a frame)\n", now - last_rx);
    }
  }
}

SfLinkStatus SfLink::status() const {
  std::lock_guard<std::recursive_mutex> lock(mu_);
  return st_;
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

  const int written = uart_write_bytes(LINK_PORT, frame, n);
  return written == static_cast<int>(n);
}

bool SfLink::sendHello() { return send(sflink::T_HELLO, nullptr, 0); }

bool SfLink::setSeats(const uint16_t* mhz, uint8_t count) {
  if (!mhz || count == 0 || count > 8) return false;
  uint8_t p[1 + 8 * 2];
  p[0] = count;
  for (uint8_t i = 0; i < count; ++i) {
    p[1 + i * 2] = static_cast<uint8_t>(mhz[i] >> 8);  // big-endian, as specified
    p[2 + i * 2] = static_cast<uint8_t>(mhz[i] & 0xFF);
  }
  {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    for (uint8_t i = 0; i < count; ++i) mhz_[i] = mhz[i];
  }
  return send(sflink::T_SET_SEATS, p, static_cast<uint8_t>(1 + count * 2));
}

bool SfLink::setFrequency(uint8_t seat, uint16_t mhz) {
  uint8_t p[3] = {seat, static_cast<uint8_t>(mhz >> 8), static_cast<uint8_t>(mhz & 0xFF)};
  const bool ok = send(sflink::T_SET_FREQ, p, sizeof(p));
  // mhz_[] is what the snapshot and /api/status read. Without this the host
  // kept reporting the frequency from the last SET_SEATS, so a retune looked
  // like it had been ignored even when the node applied it.
  if (ok && seat < 8) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    mhz_[seat] = mhz;
  }
  return ok;
}

bool SfLink::setThresholds(uint8_t seat, uint8_t enter, uint8_t exit) {
  if (seat == 0) {
    // send() takes the mutex; recording here must not hold it across the call.
    std::lock_guard<std::recursive_mutex> lk(mu_);
    enter_ = enter;
    exit_ = exit;
  }
  // send() is called after the scope above closes.
  uint8_t p[3] = {seat, enter, exit};
  return send(sflink::T_SET_THRESHOLDS, p, sizeof(p));
}

bool SfLink::arm() { return send(sflink::T_ARM, nullptr, 0); }
bool SfLink::disarm() { return send(sflink::T_DISARM, nullptr, 0); }

bool SfLink::timeSync(uint32_t host_us) {
  uint8_t p[4] = {static_cast<uint8_t>(host_us), static_cast<uint8_t>(host_us >> 8),
                  static_cast<uint8_t>(host_us >> 16), static_cast<uint8_t>(host_us >> 24)};
  return send(sflink::T_TIME_SYNC, p, sizeof(p));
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
                                                                 : "link?";
  std::snprintf(out, cap, "RF board: C5 %u.%u.%u / %u seats / %s", s.fw_major,
                s.fw_minor, s.fw_patch, s.seats_active, pair);
}

void SfLink::rxTask(void* arg) {
  auto* self = static_cast<SfLink*>(arg);
  sflink::Decoder decoder;
  uint8_t buf[128];

  for (;;) {
    const int n = uart_read_bytes(LINK_PORT, buf, sizeof(buf), pdMS_TO_TICKS(20));
    if (n <= 0) continue;
    for (int i = 0; i < n; ++i) {
      if (decoder.push(buf[i])) self->handleFrame(decoder);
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
        if (n < 9) { st_.frames_bad++; return; }
        const bool was = st_.connected;
        st_.proto = p[0];
        st_.fw_major = p[1];
        st_.fw_minor = p[2];
        st_.fw_patch = p[3];
        st_.seats_max = p[4];
        st_.seats_active = p[5];
        st_.link_pair = p[8];
        st_.version_ok = (p[0] == sflink::PROTO_VER);
        st_.connected = st_.version_ok;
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
        // {count, (seat, rssi)*count}
        if (n < 1) { st_.frames_bad++; return; }
        const uint8_t count = p[0];
        if (n < (uint8_t)(1 + count * 2)) { st_.frames_bad++; return; }
        // mu_ is already held by handleFrame's outer lock.
        for (uint8_t i = 0; i < count && i < 8; ++i) {
          const uint8_t seat = p[1 + i * 2];
          if (seat < 8) level_[seat] = p[2 + i * 2];
        }
        st_.frames_ok++;
        break;
      }
      case sflink::T_PASS: {
        // {seat, flags, enter_us(4), exit_us(4), peak}
        if (n < 11 || p[0] >= 8) { st_.frames_bad++; return; }
        // mu_ is already held by handleFrame's outer lock.
        laps_[p[0]]++;
        peak_[p[0]] = p[10];
        pass_ms_[p[0]] = now_ms();
        // enter_us is little-endian at p[2..5]; the node's own clock, which is
        // what lap timing must use.
        pass_us_[p[0]] = (uint32_t)p[2] | ((uint32_t)p[3] << 8) |
                         ((uint32_t)p[4] << 16) | ((uint32_t)p[5] << 24);
        st_.frames_ok++;
        break;
      }
      default:
        // PASS/LEVELS arrive in P2; counting them now keeps the log honest.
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
    // Re-send the host's own table, not the defaults: a reconnect must not move
    // pilots off the channels the race director set. An unset seat falls back to
    // its Raceband default.
    uint16_t table[8];
    for (uint8_t i = 0; i < 8; ++i) table[i] = mhz_[i] ? mhz_[i] : kDefaultFreqs[i];
    setSeats(table, s.seats_active ? s.seats_active : 8);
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
