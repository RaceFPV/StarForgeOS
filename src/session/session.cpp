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
  const uint32_t now = hal_millis();
  if (primed_ && now - last_ms_ < UPDATE_MS) return;
  last_ms_ = now;
  primed_ = true;

  ReceiverRouter* router = receiver_global::instance();
  if (!router) return;

  if (router->active() == ReceiverSource::C5Link) {
    SfLink* link = router->link();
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

void Session::updateFromLink(uint8_t seats) {
  ReceiverRouter* router = receiver_global::instance();
  SfLink* link = router ? router->link() : nullptr;
  if (!link) return;

  // One lock for the whole set, not seven per seat.
  SfLinkSnapshot snap;
  link->snapshot(snap);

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
    const uint16_t prev_laps = s.laps;   // capture before the assignment
    s.laps = snap.laps[i];
    s.peak = snap.peak[i];
    s.mhz = snap.mhz[i];
    s.last_pass_ms = snap.pass_ms[i];

    // Lap timing runs on the node's clock, so a slow UART cannot stretch a lap.
    // laps[] only ever counts up; a change means a pass we have not seen.
    if (snap.laps[i] != prev_laps) {
      const uint32_t enter = snap.pass_us[i];
      if (last_enter_us_[i] && enter > last_enter_us_[i]) {
        const uint32_t delta_ms = (enter - last_enter_us_[i]) / 1000;
        if (delta_ms >= MIN_LAP_TIME_MS) {
          last_lap_ms_[i] = (uint16_t)(delta_ms > 65535 ? 65535 : delta_ms);
          if (best_lap_ms_[i] == 0 || last_lap_ms_[i] < best_lap_ms_[i]) {
            best_lap_ms_[i] = last_lap_ms_[i];
          }
        }
      }
      if (enter) last_enter_us_[i] = enter;
    }
    s.last_lap_ms = last_lap_ms_[i];
    s.best_lap_ms = best_lap_ms_[i];
    s.enter = snap.enter;
    s.exit = snap.exit;
  }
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

bool Session::bumpSeatFrequency(uint8_t seat) {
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
  const uint16_t next = kRaceband[(idx + 1) % 8];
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
