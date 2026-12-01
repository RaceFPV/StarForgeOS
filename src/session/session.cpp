#include "session/session.h"

#include "freertos/FreeRTOS.h"  // portMUX for the cross-task seat view
#include "config/bands.h"
#include "link/seat_health.h"      // stepRaceband

// Guards seats_ between the timing task and the HTTP task.
static portMUX_TYPE seat_mux_ = portMUX_INITIALIZER_UNLOCKED;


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
  lap_[seat].reset();
  seats_[seat].laps = 0;
  seats_[seat].last_lap_ms = 0;
  seats_[seat].best_lap_ms = 0;
}

// Push a seat's timing into the snapshot the web task and the UI read.
void Session::publishSeat(uint8_t seat) {
  portENTER_CRITICAL(&seat_mux_);
  seats_[seat].laps = lap_[seat].laps();
  seats_[seat].last_lap_ms = lap_[seat].lastMs();
  seats_[seat].best_lap_ms = lap_[seat].bestMs();
  portEXIT_CRITICAL(&seat_mux_);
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
  if (seat >= 8) return 0;
  return lap_[seat].history(out, max);   // oldest first; see lap_timer.h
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
      if (lap_[i].onCrossing(snap.pass_us[i], armed_, MIN_LAP_TIME_MS)) publishSeat(i);
      node_laps_[i] = snap.laps[i];
    }
    s.laps = lap_[i].laps();
    s.last_lap_ms = lap_[i].lastMs();
    s.best_lap_ms = lap_[i].bestMs();
    s.enter = snap.enter;
    s.exit = snap.exit;
  }

  // The node reports rssi 1 for a seat with no frequency (seat_engine's
  // sentinel), not a quiet one. If every active seat says that after the board
  // has been lively, the node has lost its table - typically a reboot short
  // enough not to trip the link timeout. Re-send it rather than wait for a
  // human to power-cycle the timer.
  if (!sf::allSeatsUntuned(snap.level, seats)) ever_lively_ = true;
  if (ever_lively_ && sf::allSeatsUntuned(snap.level, seats)) {
    const uint32_t now = hal_millis();
    if (all_off_since_ms_ == 0) {
      all_off_since_ms_ = now;
    } else if (now - all_off_since_ms_ > 3000) {
      // The host's own table is the source of truth; an unset seat falls back
      // to its Raceband default rather than sending 0 (which means "off").
      uint16_t table[8];
      for (uint8_t i = 0; i < seats; ++i) {
        const uint16_t m = link->seatMHz(i);
        table[i] = m ? m : sf::kBandTable[sf::kBandR][i];
      }
      const bool ok = link->setSeats(table, seats);
      log_fmt("node lost its seat table: re-sent %u frequencies (%s)\n",
              (unsigned)seats, ok ? "sent" : "busy");
      all_off_since_ms_ = now;   // rate limit; retried if it did not take
    }
  } else {
    all_off_since_ms_ = 0;
  }
}

// The link is usable only when the router chose it AND the daughterboard is
// answering. Three methods used to spell this out separately.
SfLink* Session::activeLink() const {
  ReceiverRouter* router = receiver_global::instance();
  if (!router || router->active() != ReceiverSource::C5Link) return nullptr;
  SfLink* link = router->link();
  return (link && link->status().connected) ? link : nullptr;
}

bool Session::setThresholds(uint8_t enter, uint8_t exit) {
  SfLink* link = activeLink();
  if (!link) return false;
  bool ok = false;
  for (uint8_t i = 0; i < 8; ++i) ok = link->setThresholds(i, enter, exit) || ok;
  log_fmt("node thresholds: enter=%u exit=%u (%s)\n", enter, exit, ok ? "sent" : "busy");
  return ok;
}

bool Session::setSeatFrequency(uint8_t seat, uint16_t mhz) {
  SfLink* link = activeLink();
  if (!link || seat >= 8) return false;
  const bool ok = link->setFrequency(seat, mhz);
  if (ok) seats_[seat].mhz = mhz;
  return ok;
}

bool Session::bumpSeatFrequency(uint8_t seat, int dir) {
  SfLink* link = activeLink();
  if (!link || seat >= 8) return false;

  // Step within the Raceband. An off-band frequency steps from its nearest
  // channel instead of jumping to R1 (see config/bands.h).
  const uint16_t next = sf::stepRaceband(link->seatMHz(seat), dir);
  const bool ok = link->setFrequency(seat, next);
  if (ok) seats_[seat].mhz = next;
  return ok;
}

// The HTTP task reads seats_ while the timing task writes it, so a snapshot is
// copied under a spinlock: a torn read could pair a lap count with another
// pilot's times.
SeatSnapshot Session::seat(uint8_t i) const {
  if (i >= 8) return SeatSnapshot{};
  portENTER_CRITICAL(&seat_mux_);
  const SeatSnapshot copy = seats_[i];
  portEXIT_CRITICAL(&seat_mux_);
  return copy;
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
