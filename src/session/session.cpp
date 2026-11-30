#include "session/session.h"

#include "link/receiver_source.h"
#include "link/sf_link.h"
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
  ReceiverRouter* router = receiver_global::instance();
  const ReceiverSource src = router ? router->active() : ReceiverSource::SpiRx5808;

  if (src == ReceiverSource::C5Link) {
    SfLink* link = router->link();
    const uint8_t seats = router->seatCount();
    seat_count_ = seats ? seats : 1;
    if (link && link->status().connected) {
      updateFromLink(seat_count_);
    }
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

  for (uint8_t i = 0; i < 8; ++i) {
    SeatSnapshot& s = seats_[i];
    if (i >= seats) {
      s.present = false;
      continue;
    }
    s.present = true;
    s.rssi = link->level(i);
    s.laps = link->laps(i);
    s.peak = link->peak(i);
    s.last_pass_ms = link->lastPassMs(i);
    // Thresholds and per-seat frequency come back over the link in the next
    // pass; until then the host reports what it last set.
    s.enter = link->enterThreshold();
    s.exit = link->exitThreshold();
    s.mhz = link->seatMHz(i);
  }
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
