#include "session/session.h"

#include "freertos/FreeRTOS.h"  // portMUX for the cross-task seat view
#include "config/bands.h"
#include "link/seat_health.h"   // allSeatsUntuned
#include "link/sf_link.h"
#include "platform/hal.h"

// Guards seats_ between the main loop and the HTTP task.
static portMUX_TYPE seat_mux_ = portMUX_INITIALIZER_UNLOCKED;

namespace {
Session* g_session = nullptr;
}  // namespace

namespace session_global {
Session* instance() { return g_session; }
void setInstance(Session* s) { g_session = s; }
}  // namespace session_global

void Session::begin() {
  seat_count_ = 8;
  for (uint8_t i = 0; i < 8; ++i) {
    seats_[i] = SeatSnapshot{};
    seats_[i].index = i;
  }
  session_global::setInstance(this);
}

bool Session::beginHistory() {
  if (hist_) return true;
  hist_ = new RssiSample[RSSI_HISTORY_SIZE];
  if (!hist_) return false;
  clearHistory();
  log_fmt("RSSI history: %u samples (%u bytes)\n", (unsigned)RSSI_HISTORY_SIZE,
          (unsigned)(RSSI_HISTORY_SIZE * sizeof(RssiSample)));
  return true;
}

void Session::clearHistory() {
  hist_head_ = 0;
  hist_len_ = 0;
}

void Session::recordHistory(uint32_t now) {
  if (!hist_) return;
  hist_[hist_head_].timestamp_ms = now;
  hist_[hist_head_].rssi = seats_[selected_].rssi;
  hist_head_ = (hist_head_ + 1u) % RSSI_HISTORY_SIZE;
  if (hist_len_ < RSSI_HISTORY_SIZE) ++hist_len_;
}

bool Session::rssiHistorySample(uint32_t i, RssiSample& out) const {
  if (!hist_ || i >= hist_len_) return false;
  const uint32_t oldest = (hist_head_ + RSSI_HISTORY_SIZE - hist_len_) % RSSI_HISTORY_SIZE;
  out = hist_[(oldest + i) % RSSI_HISTORY_SIZE];
  return true;
}

SfLink* Session::activeLink() const {
  SfLink* link = sflink_global::instance();
  return (link && link->status().connected) ? link : nullptr;
}

bool Session::linkConnected() const { return activeLink() != nullptr; }

const char* Session::source() const { return linkConnected() ? "c5" : "none"; }

void Session::update() {
  const uint32_t now = hal_millis();
  if (primed_ && now - last_ms_ < UPDATE_MS) return;
  last_ms_ = now;
  primed_ = true;

  SfLink* link = sflink_global::instance();
  if (link && pending_arm_ != 0) {
    const bool arm = pending_arm_ > 0;
    const bool ok = arm ? link->arm() : link->disarm();
    log_fmt("race: %s (%s)\n", arm ? "armed" : "disarmed", ok ? "sent" : "link busy");
    pending_arm_ = 0;
  }

  if (link) updateFromLink(link);
  recordHistory(now);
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
  race_start_ms_ = hal_millis();
  for (uint8_t i = 0; i < 8; ++i) resetSeatTiming(i);
  clearHistory();
  pending_arm_ = 1;   // applied by update() on the main task
}

void Session::stopRace() {
  armed_ = false;
  pending_arm_ = -1;
  log_line("race: disarmed\n");
}

void Session::clearLaps() {
  for (uint8_t i = 0; i < 8; ++i) resetSeatTiming(i);
}

uint8_t Session::lapHistory(uint8_t seat, uint16_t* out, uint8_t max) const {
  if (seat >= 8) return 0;
  return lap_[seat].history(out, max);   // oldest first; see lap_timer.h
}

uint8_t Session::lapPeaks(uint8_t seat, uint8_t* out, uint8_t max) const {
  if (seat >= 8) return 0;
  return lap_[seat].historyPeaks(out, max);
}

uint16_t Session::totalLaps() const {
  uint16_t total = 0;
  for (uint8_t i = 0; i < 8; ++i) total = static_cast<uint16_t>(total + lap_[i].laps());
  return total;
}

void Session::selectSeat(uint8_t seat) {
  if (seat >= 8) return;
  if (seat != selected_) {
    selected_ = seat;
    // One trace, one pilot: a spliced history would read as two levels at once.
    clearHistory();
  }
}

void Session::updateFromLink(SfLink* link) {
  // One lock for the whole set, not seven per seat.
  SfLinkSnapshot snap;
  link->snapshot(snap);

  // Thresholds live in NVS on the host, but the node keeps its own until told.
  // Push the saved pair once per connection, so a reboot does not silently fall
  // back to node defaults.
  if (snap.connected && !link_was_connected_) {
    // The node restarted its microsecond clock with the connection; without the
    // rebase its first laps would look out-of-order and be dropped.
    for (uint8_t i = 0; i < 8; ++i) lap_[i].rebase();
    for (uint8_t i = 0; i < 8; ++i) link->setThresholds(i, enter_, exit_);
    log_fmt("node thresholds pushed: enter=%u exit=%u\n", enter_, exit_);
  }
  link_was_connected_ = snap.connected;

  if (!snap.connected) {
    // Keep the last levels on screen rather than blanking during a hiccup, but
    // stop claiming they are live.
    for (uint8_t i = 0; i < 8; ++i) seats_[i].present = seats_[i].present && i < seat_count_;
    return;
  }

  if (snap.seats_max > 0) {
    seat_count_ = snap.seats_max > 8 ? 8 : (snap.seats_max < 2 ? 2 : snap.seats_max);
  }
  const uint8_t seats = seat_count_;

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
      if (lap_[i].onCrossing(snap.pass_us[i], armed_, MIN_LAP_TIME_MS, nullptr, snap.peak[i])) {
        publishSeat(i);
      }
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

bool Session::setThresholds(uint8_t enter, uint8_t exit) {
  enter_ = enter;
  exit_ = exit;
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

// The HTTP task reads seats_ while the main loop writes it, so a snapshot is
// copied under a spinlock: a torn read could pair a lap count with another
// pilot's times.
SeatSnapshot Session::seat(uint8_t i) const {
  if (i >= 8) return SeatSnapshot{};
  portENTER_CRITICAL(&seat_mux_);
  const SeatSnapshot copy = seats_[i];
  portEXIT_CRITICAL(&seat_mux_);
  return copy;
}
