#include "session/session.h"

#include <new>

#include "freertos/FreeRTOS.h"  // portMUX for the cross-task seat view
#include "config/bands.h"
#include "link/seat_health.h"   // allSeatsUntuned
#include "link/sf_link.h"
#include "platform/hal.h"
#include "settings/settings.h"

namespace {
// Guards everything three tasks share: the seat snapshots, the lap timers, the
// race state, the thresholds and the RSSI ring. The main loop writes them, the
// HTTP and LCD tasks read them - and start/clear a race or change the pilot from
// their own task. It nests (portMUX is recursive). Nothing that can block (the link, the log, NVS) may run while it is held.
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

struct Guard {
  Guard() { portENTER_CRITICAL(&g_mux); }
  ~Guard() { portEXIT_CRITICAL(&g_mux); }
  Guard(const Guard&) = delete;
  Guard& operator=(const Guard&) = delete;
};

constexpr uint8_t kSeats = cfg::kMaxSeats;

Session* g_session = nullptr;
}  // namespace

namespace session_global {
Session* instance() { return g_session; }
void setInstance(Session* s) { g_session = s; }
}  // namespace session_global

void Session::begin() {
  seat_count_ = settings::pilotCount();
  // Installed without a push: the connect handler sends every seat its pair.
  thr_ = settings::thresholds();
  for (uint8_t i = 0; i < kSeats; ++i) {
    seats_[i] = SeatSnapshot{};
    seats_[i].index = i;
    seat_thr_[i] = settings::seatThresholds(i);
  }
  session_global::setInstance(this);
}

bool Session::beginHistory() {
  if (hist_) return true;
  // nothrow: exceptions are off, so a plain new would abort() on a short heap
  // instead of booting without the trace.
  RssiSample* ring = new (std::nothrow) RssiSample[RSSI_HISTORY_SIZE];
  if (!ring) {
    log_line("WARNING: no memory for the RSSI history - exports will carry laps only");
    return false;
  }
  {
    Guard g;
    hist_ = ring;
    hist_total_ = 0;
  }
  log_fmt("RSSI history: %u samples (%u bytes)\n", (unsigned)RSSI_HISTORY_SIZE,
          (unsigned)(RSSI_HISTORY_SIZE * sizeof(RssiSample)));
  return true;
}

void Session::clearHistory() {
  Guard g;
  hist_total_ = 0;
}

void Session::recordHistory(uint32_t now) {
  Guard g;
  if (!hist_) return;
  RssiSample& s = hist_[hist_total_ % RSSI_HISTORY_SIZE];
  s.timestamp_ms = now;
  s.rssi = seats_[selected_].rssi;
  ++hist_total_;
}

Session::HistoryRange Session::rssiHistory() const {
  // Once the ring is full, leave the oldest sixteenth out: those samples are
  // about to be overwritten, and at 20 Hz this buys the reader 12 s or more.
  constexpr uint32_t kUsable = RSSI_HISTORY_SIZE - RSSI_HISTORY_SIZE / 16;
  Guard g;
  HistoryRange r;
  if (!hist_) return r;
  r.count = hist_total_ < kUsable ? hist_total_ : kUsable;
  r.first = hist_total_ - r.count;
  return r;
}

bool Session::rssiHistorySample(uint32_t seq, RssiSample& out) const {
  Guard g;
  if (!hist_ || seq >= hist_total_ || hist_total_ - seq > RSSI_HISTORY_SIZE) return false;
  out = hist_[seq % RSSI_HISTORY_SIZE];
  return true;
}

SfLink* Session::activeLink() const {
  SfLink* link = sflink_global::instance();
  return (link && link->connected()) ? link : nullptr;
}

bool Session::linkConnected() const { return activeLink() != nullptr; }

const char* Session::source() const { return linkConnected() ? "c5" : "none"; }

void Session::update() {
  const uint32_t now = hal_millis();
  if (primed_ && now - last_ms_ < UPDATE_MS) return;
  last_ms_ = now;
  primed_ = true;

  SfLink* link = sflink_global::instance();
  if (link) {
    // Taken and cleared in one step: a start or stop pressed while this one is
    // being sent stays pending for the next pass.
    int8_t arm = 0;
    {
      Guard g;
      arm = pending_arm_;
      pending_arm_ = 0;
    }
    if (arm != 0) {
      const bool ok = arm > 0 ? link->arm() : link->disarm();
      log_fmt("race: %s (%s)\n", arm > 0 ? "armed" : "disarmed", ok ? "sent" : "link busy");
    }
  }

  if (link) {
    // The link keeps the count the node should be scanning; the stored one is
    // the source of truth, so hand over a change (boot, or a new count from the
    // web/LCD) and push the masked table. No-op while the link is still down -
    // the connect handler sends it as soon as a node answers.
    const uint8_t seats = seat_count_;
    if (link->activeSeatCount() != seats) {
      link->setActiveSeatCount(seats);
      link->pushSeatTable();
    }
    updateFromLink(link);
  }
  recordHistory(now);
}

bool Session::setPilotCount(uint8_t n) {
  if (n < 1 || n > kSeats) return false;
  std::lock_guard<std::mutex> change(change_mu_);
  const bool saved = settings::setPilotCount(n);
  if (n == seat_count_) return saved;
  {
    Guard g;
    // Seats that no longer exist lose their lap state: the total and the lap
    // lists must match what is on screen, and a seat that comes back later
    // starts clean rather than reappearing with an old race on it.
    for (uint8_t i = n; i < seat_count_ && i < kSeats; ++i) resetSeatTiming(i);
    if (selected_ >= n) {
      selected_ = 0;
      clearHistory();
    }
    seat_count_ = n;
  }
  log_fmt("session: pilots=%u\n", (unsigned)n);
  return saved;
}

void Session::resetSeatTiming(uint8_t seat) {
  Guard g;
  lap_[seat].reset();
  seats_[seat].laps = 0;
  seats_[seat].last_lap_ms = 0;
  seats_[seat].best_lap_ms = 0;
}

void Session::startRace() {
  log_fmt("session: startRace, seats=%u\n", (unsigned)seat_count_);
  const uint32_t now = hal_millis();
  Guard g;  // one step: no crossing may land between arming and the reset
  armed_ = true;
  race_start_ms_ = now;
  for (uint8_t i = 0; i < kSeats; ++i) resetSeatTiming(i);
  clearHistory();
  pending_arm_ = 1;   // applied by update() on the main task
}

void Session::stopRace() {
  Guard g;
  armed_ = false;
  pending_arm_ = -1;
}

bool Session::raceActive() const {
  Guard g;
  return armed_;
}

uint32_t Session::raceStartMs() const {
  Guard g;
  return race_start_ms_;
}

void Session::clearLaps() {
  Guard g;
  for (uint8_t i = 0; i < kSeats; ++i) resetSeatTiming(i);
}

uint8_t Session::lapHistory(uint8_t seat, uint16_t* out, uint8_t max, uint8_t* peaks,
                            sf::LapTimer::Window* window) const {
  if (seat >= kSeats) return 0;
  Guard g;
  return lap_[seat].history(out, max, peaks, window);
}

uint16_t Session::totalLaps() const {
  uint16_t total = 0;
  Guard g;
  for (uint8_t i = 0; i < kSeats; ++i) total = static_cast<uint16_t>(total + lap_[i].laps());
  return total;
}

void Session::selectSeat(uint8_t seat) {
  Guard g;
  if (seat >= seat_count_) return;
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
  if (snap.connected && (!link_was_connected_ || snap.node_boots != node_boots_)) {
    nodeRestarted(link);
  }
  link_was_connected_ = snap.connected;
  node_boots_ = snap.node_boots;

  // The count is the stored preference (1..8), never the node's slot count:
  // a board set to two pilots must not grow back to eight because the
  // daughterboard reports eight.
  const uint8_t seats = seat_count_;

  if (!snap.connected) {
    // Keep the last levels on screen rather than blanking during a hiccup, but
    // stop claiming they are live.
    Guard g;
    for (uint8_t i = 0; i < kSeats; ++i) seats_[i].present = seats_[i].present && i < seats;
    return;
  }

  {
    Guard g;
    for (uint8_t i = 0; i < kSeats; ++i) {
      SeatSnapshot& s = seats_[i];
      s.present = i < seats;
      if (!s.present) continue;
      s.rssi = snap.level[i];
      s.peak = snap.peak[i];
      s.mhz = snap.mhz[i];
      s.last_pass_ms = snap.pass_ms[i];

      // Lap timing runs on the node's clock, so a slow UART cannot stretch a lap.
      // laps[] only ever counts up; a change means a pass we have not seen.
      if (snap.laps[i] != node_laps_[i]) {
        lap_[i].onCrossing(snap.pass_us[i], armed_, MIN_LAP_TIME_MS, nullptr, snap.peak[i]);
        node_laps_[i] = snap.laps[i];
      }
      s.laps = lap_[i].laps();
      s.last_lap_ms = lap_[i].lastMs();
      s.best_lap_ms = lap_[i].bestMs();
      s.enter = snap.enter;
      s.exit = snap.exit;
    }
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
      // The host's own table is the source of truth; the same masked push the
      // connect handler sends re-programs the active seats and leaves the
      // unused tail off.
      const bool ok = link->pushSeatTable();
      nodeRestarted(link);
      log_fmt("node lost its seat table: re-sent %u frequencies (%s)\n",
              (unsigned)seats, ok ? "sent" : "busy");
      all_off_since_ms_ = now;   // rate limit; retried if it did not take
    }
  } else {
    all_off_since_ms_ = 0;
  }
}

// The node came up fresh: it runs on its own default thresholds, and its clock
// started over, so against the old baselines every crossing would look
// out-of-order and be dropped.
void Session::nodeRestarted(SfLink* link) {
  {
    Guard g;
    for (uint8_t i = 0; i < kSeats; ++i) lap_[i].rebase();
  }
  std::lock_guard<std::mutex> change(change_mu_);
  pushThresholds(link);
}

// Every seat's effective pair: its own, else the global one. Call with
// change_mu_ held, so an older pair cannot be sent after a newer one.
bool Session::pushThresholds(SfLink* link) {
  bool ok = false;
  for (uint8_t i = 0; i < kSeats; ++i) {
    const sf::StoredThresholds t = seatThresholds(i);
    ok = link->setThresholds(i, t.enter, t.exit) || ok;
  }
  const sf::StoredThresholds global = thresholds();
  log_fmt("node thresholds: enter=%u exit=%u (%s)\n", global.enter, global.exit,
          ok ? "sent" : "busy");
  return ok;
}

bool Session::setThresholds(uint8_t enter, uint8_t exit) {
  std::lock_guard<std::mutex> change(change_mu_);
  {
    Guard g;
    thr_ = {enter, exit};
  }
  settings::setThresholds(enter, exit);
  SfLink* link = activeLink();
  return link && pushThresholds(link);
}

sf::StoredThresholds Session::thresholds() const {
  Guard g;
  return thr_;
}

sf::StoredThresholds Session::seatThresholds(uint8_t seat, bool* own) const {
  Guard g;
  const bool has_own = seat < kSeats && seat_thr_[seat].enter != 0;
  if (own) *own = has_own;
  return has_own ? seat_thr_[seat] : thr_;
}

bool Session::setSeatThresholds(uint8_t seat, uint8_t enter, uint8_t exit, bool* pushed) {
  if (pushed) *pushed = false;
  if (seat >= seat_count_ || seat >= kSeats) return false;
  if (enter == 0) exit = 0;       // clear: the seat follows the global pair again
  else if (enter <= exit) return false;

  std::lock_guard<std::mutex> change(change_mu_);
  {
    Guard g;
    seat_thr_[seat] = {enter, exit};
  }
  settings::setSeatThresholds(seat, enter, exit);
  const sf::StoredThresholds t = seatThresholds(seat);
  SfLink* link = activeLink();
  const bool ok = link && link->setThresholds(seat, t.enter, t.exit);
  if (pushed) *pushed = ok;
  log_fmt("seat %u thresholds: %s enter=%u exit=%u (%s)\n", (unsigned)seat,
          enter ? "own" : "global", t.enter, t.exit, ok ? "sent" : "no link");
  return true;
}

bool Session::setSeatFrequency(uint8_t seat, uint16_t mhz) {
  SfLink* link = activeLink();
  if (!link || seat >= seat_count_ || seat >= kSeats) return false;
  if (!link->setFrequency(seat, mhz)) return false;
  Guard g;
  seats_[seat].mhz = mhz;
  return true;
}

// Step within the Raceband. An off-band frequency steps from its nearest
// channel instead of jumping to R1 (see config/bands.h).
bool Session::bumpSeatFrequency(uint8_t seat, int dir) {
  SfLink* link = activeLink();
  return link && setSeatFrequency(seat, sf::stepRaceband(link->seatMHz(seat), dir));
}

// Copied under the lock: a torn read could pair a lap count with another
// pilot's times.
SeatSnapshot Session::seat(uint8_t i) const {
  if (i >= kSeats) return SeatSnapshot{};
  Guard g;
  return seats_[i];
}
