#include "session/session.h"

#include "config/config.h"

#if SF_MULTIPILOT

#include "link/receiver_source.h"
#include "link/sf_link.h"
#include "platform/hal.h"
#include "timing_core.h"

namespace {
Session* g_session = nullptr;
}  // namespace

namespace session_global {
Session* instance() { return g_session; }
void setInstance(Session* s) { g_session = s; }
}  // namespace session_global

void Session::begin(TimingCore* core) {
  core_ = core;
  seat_count_ = 1;
  for (uint8_t i = 0; i < 8; ++i) {
    seats_[i] = SeatSnapshot{};
    seats_[i].index = i;
  }
  session_global::setInstance(this);
}

void Session::update() {
  // Tell the router whether a source change would be safe: nothing timed yet.
  if (ReceiverRouter* r = receiver_global::instance()) {
    uint32_t timed = 0;
    for (uint8_t i = 0; i < 8; ++i) timed += seats_[i].laps;
    r->setPromotionAllowed(!armed_ && timed == 0);
  }
  const uint32_t now = hal_millis();
  if (primed_ && now - last_ms_ < UPDATE_MS) return;
  last_ms_ = now;
  primed_ = true;

  ReceiverRouter* router = receiver_global::instance();
  if (!router) return;

  if (router->active() == ReceiverSource::C5Link) {
    SfLink* link = router->link();

    if (pending_arm_ != 0 && link) {
      const bool arm = pending_arm_ > 0;
      const bool ok = arm ? link->arm() : link->disarm();
      log_fmt("race: %s (%s)\n", arm ? "armed" : "disarmed", ok ? "sent" : "link busy");
      pending_arm_ = 0;
    }

    const uint8_t seats = router->seatCount() ? router->seatCount() : 1;
    seat_count_ = seats;
    if (link) updateFromLink(seats);
    return;
  }

  seat_count_ = 1;
  updateFromCore();
}

void Session::updateFromCore() {
  if (!core_) return;
  SeatSnapshot& s = seats_[0];
  s.present = true;
  s.rssi = core_->getCurrentRSSI();
  s.enter = core_->getEnterRssi();
  s.exit = core_->getExitRssi();
  s.peak = core_->getPeakRSSI();
  s.laps = core_->getLapCount();
  s.mhz = core_->getCurrentFrequency();
}

void Session::resetSeatTiming(uint8_t seat) {
  laps_[seat] = 0;
  hist_head_[seat] = 0;
  hist_len_[seat] = 0;
  last_lap_ms_[seat] = 0;
  best_lap_ms_[seat] = 0;
  last_enter_us_[seat] = 0;
  seats_[seat].laps = 0;
  seats_[seat].last_lap_ms = 0;
  seats_[seat].best_lap_ms = 0;
}

void Session::recordLap(uint8_t seat, uint16_t ms) {
  last_lap_ms_[seat] = ms;
  if (best_lap_ms_[seat] == 0 || ms < best_lap_ms_[seat]) best_lap_ms_[seat] = ms;
  laps_[seat]++;
  hist_[seat][hist_head_[seat]] = ms;
  hist_head_[seat] = (uint8_t)((hist_head_[seat] + 1) % HIST_MAX);
  if (hist_len_[seat] < HIST_MAX) hist_len_[seat]++;
  seats_[seat].laps = laps_[seat];
  seats_[seat].last_lap_ms = ms;
  seats_[seat].best_lap_ms = best_lap_ms_[seat];
}

void Session::startRace() {
  log_fmt("session: startRace, seats=%u\n", (unsigned)seat_count_);
  armed_ = true;
  for (uint8_t i = 0; i < 8; ++i) resetSeatTiming(i);
  ReceiverRouter* router = receiver_global::instance();
  if (router && router->active() == ReceiverSource::C5Link) {
    pending_arm_ = 1;   // applied by update() on the main task
  } else {
    log_line("race: armed (single-seat source)\n");
  }
}

void Session::stopRace() {
  armed_ = false;
  ReceiverRouter* router = receiver_global::instance();
  if (router && router->active() == ReceiverSource::C5Link) pending_arm_ = -1;
  log_line("race: disarmed\n");
}

void Session::clearLaps() {
  for (uint8_t i = 0; i < 8; ++i) resetSeatTiming(i);
}

uint8_t Session::lapHistory(uint8_t seat, uint16_t* out, uint8_t max) const {
  if (seat >= 8 || !out) return 0;
  const uint8_t len = hist_len_[seat];
  const uint8_t n = len < max ? len : max;
  // Oldest first: the ring's write head is one past the newest entry.
  const uint8_t start = (uint8_t)((hist_head_[seat] + HIST_MAX - len) % HIST_MAX);
  for (uint8_t i = 0; i < n; ++i) {
    out[i] = hist_[seat][(start + i) % HIST_MAX];
  }
  return n;
}

void Session::updateFromLink(uint8_t seats) {
  ReceiverRouter* router = receiver_global::instance();
  SfLink* link = router ? router->link() : nullptr;
  if (!link) return;

  // One lock for the whole set, not seven per seat.
  SfLinkSnapshot snap;
  link->snapshot(snap);

  // Thresholds live in NVS on the host, but the node keeps its own until told.
  // Push the saved pair once per connection, so a reboot does not silently fall
  // back to node defaults.
  if (snap.connected && !link_was_connected_ && core_) {
    const uint8_t en = core_->getEnterRssi();
    const uint8_t ex = core_->getExitRssi();
    for (uint8_t i = 0; i < 8; ++i) link->setThresholds(i, en, ex);
    log_fmt("node thresholds pushed: enter=%u exit=%u\n", en, ex);
  }
  link_was_connected_ = snap.connected;

  if (!snap.connected) {
    // Keep the last levels on screen rather than blanking during a hiccup, but
    // stop claiming they are live.
    for (uint8_t i = 0; i < 8; ++i) seats_[i].present = seats_[i].present && i < seats;
    return;
  }

  for (uint8_t i = 0; i < 8; ++i) {
    SeatSnapshot& s = seats_[i];
    if (i >= seats) {
      s.present = false;
      continue;
    }
    s.present = true;
    s.rssi = snap.level[i];
    s.peak = snap.peak[i];
    s.mhz = snap.mhz[i];
    s.last_pass_ms = snap.pass_ms[i];

    // Lap timing runs on the node's clock, so a slow UART cannot stretch a lap.
    // laps[] only ever counts up; a change means a pass we have not seen.
    if (snap.laps[i] != node_laps_[i]) {
      const uint32_t enter = snap.pass_us[i];
      if (armed_ && last_enter_us_[i] && enter > last_enter_us_[i]) {
        const uint32_t delta_ms = (enter - last_enter_us_[i]) / 1000;
        if (delta_ms >= MIN_LAP_TIME_MS) {
          recordLap(i, (uint16_t)(delta_ms > 65535 ? 65535 : delta_ms));
        }
      }
      // Always move the reference, armed or not: the first lap of a race must
      // not be measured from a crossing that happened before the start.
      if (enter) last_enter_us_[i] = enter;
      node_laps_[i] = snap.laps[i];
    }
    s.laps = laps_[i];
    s.last_lap_ms = last_lap_ms_[i];
    s.best_lap_ms = best_lap_ms_[i];
    s.enter = snap.enter;
    s.exit = snap.exit;
  }
}

bool Session::setThresholds(uint8_t enter, uint8_t exit) {
  ReceiverRouter* router = receiver_global::instance();
  if (!router || router->active() != ReceiverSource::C5Link) return false;
  SfLink* link = router->link();
  if (!link || !link->status().connected) return false;
  bool ok = false;
  for (uint8_t i = 0; i < 8; ++i) ok = link->setThresholds(i, enter, exit) || ok;
  log_fmt("node thresholds: enter=%u exit=%u (%s)\n", enter, exit, ok ? "sent" : "busy");
  return ok;
}

bool Session::setSeatFrequency(uint8_t seat, uint16_t mhz) {
  ReceiverRouter* router = receiver_global::instance();
  if (!router || router->active() != ReceiverSource::C5Link) return false;
  SfLink* link = router->link();
  if (!link || !link->status().connected || seat >= 8) return false;
  const bool ok = link->setFrequency(seat, mhz);
  if (ok) seats_[seat].mhz = mhz;
  return ok;
}

bool Session::bumpSeatFrequency(uint8_t seat, int dir) {
  ReceiverRouter* router = receiver_global::instance();
  if (!router || router->active() != ReceiverSource::C5Link) return false;
  SfLink* link = router->link();
  if (!link || !link->status().connected || seat >= 8) return false;

  // Raceband R1..R8. The node holds these per seat; stepping here keeps the
  // touchscreen to one gesture and no extra screen.
  static const uint16_t kRaceband[8] = {5658, 5695, 5732, 5769,
                                        5806, 5843, 5880, 5917};
  const uint16_t current = link->seatMHz(seat);
  int idx = -1;
  for (int i = 0; i < 8; ++i) {
    if (kRaceband[i] == current) { idx = i; break; }
  }
  if (dir == 0) dir = 1;
  const uint16_t next = kRaceband[((idx + dir) % 8 + 8) % 8];
  const bool ok = link->setFrequency(seat, next);
  if (ok) seats_[seat].mhz = next;
  return ok;
}

SeatSnapshot Session::seat(uint8_t i) const {
  if (i >= 8) return SeatSnapshot{};
  return seats_[i];
}

const char* Session::source() const {
  ReceiverRouter* router = receiver_global::instance();
  if (!router) return "none";
  switch (router->active()) {
    case ReceiverSource::C5Link: return "c5";
    case ReceiverSource::SpiRx5808: return "spi";
    default: return "none";
  }
}

#endif  // SF_MULTIPILOT
