#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "config/bands.h"
#include "driver/uart.h"
#include "glue.h"
#include "link/sf_link.h"
#include "platform/hal.h"
#include "platform/nvs_store.h"
#include "platform/spiffs_vfs.h"
#include "session/session.h"
#include "settings/settings.h"

int64_t sim_us = 5000000;
std::deque<uint8_t> to_node, to_host;

// --- the host's platform -----------------------------------------------------
namespace {
struct NoMoreData {};               // unwinds the endless receive task
void (*rx_task)(void*) = nullptr;
void* rx_arg = nullptr;
std::map<std::string, uint32_t> nvs;
bool verbose = false;
}  // namespace

int64_t esp_timer_get_time() { return sim_us; }
uint32_t hal_millis() { return static_cast<uint32_t>(sim_us / 1000); }
void log_line(const char* s) { if (verbose) printf("  | %s\n", s); }
void log_fmt(const char* f, ...) {
    if (!verbose) return;
    va_list ap;
    va_start(ap, f);
    printf("  | ");
    vprintf(f, ap);
    va_end(ap);
}
int xTaskCreate(void (*fn)(void*), const char*, int, void* arg, int, void*) {
    rx_task = fn;
    rx_arg = arg;
    return 1;
}
int uart_write_bytes(int, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    if (node::powered) to_node.insert(to_node.end(), p, p + len);
    return static_cast<int>(len);
}
int uart_read_bytes(int, void* out, size_t cap, unsigned) {
    if (to_host.empty()) throw NoMoreData{};
    size_t n = 0;
    for (; n < cap && !to_host.empty(); ++n) {
        static_cast<uint8_t*>(out)[n] = to_host.front();
        to_host.pop_front();
    }
    return static_cast<int>(n);
}
NvsStore::NvsStore(const char*, bool) { open_ = true; }
bool NvsStore::close() { return true; }
uint8_t NvsStore::getUChar(const char* k, uint8_t d) const { return nvs.count(k) ? nvs[k] : d; }
uint32_t NvsStore::getUInt(const char* k, uint32_t d) const { return nvs.count(k) ? nvs[k] : d; }
void NvsStore::putUChar(const char* k, uint8_t v) { nvs[k] = v; }
void NvsStore::putUInt(const char* k, uint32_t v) { nvs[k] = v; }
bool spiffs_ready() { return false; }
bool spiffs_exists(const char*) { return false; }
void spiffs_vfs_path(const char*, char* out, size_t n) { snprintf(out, n, "/nonexistent"); }

// --- the race ----------------------------------------------------------------
namespace {
SfLink host_link;
Session session;
uint8_t floor_level = 60;
int64_t pass_at[8] = {};            // centre of the pass a seat is flying, 0 = none
int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { ++failures; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

// Everything both boards do, one millisecond at a time.
void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
        sim_us += 1000;
        for (unsigned s = 0; s < 8; ++s) {
            // A quad flies in and out over ~400 ms around the centre.
            const int64_t off = llabs(sim_us - pass_at[s]) / 1000;
            node::level(s, off < 200 ? static_cast<uint8_t>(210 - off * 150 / 200) : floor_level);
        }
        node::tick();
        try { rx_task(rx_arg); } catch (const NoMoreData&) {}
        if (sim_us / 1000 % 10 == 0) {
            host_link.poll();
            session.update();
        }
    }
}

void pass(unsigned seat) {
    pass_at[seat] = sim_us + 300000;
    run(1000);                      // in, out, and the node's merge window
}
bool near(uint32_t got, uint32_t want) { return got + 30 >= want && got <= want + 30; }
}  // namespace

int main(int argc, char**) {
    verbose = argc > 1;
    settings::load();
    settings::setPilotCount(3);
    session.begin();
    session.beginHistory();
    host_link.begin();

    puts("no daughterboard: nothing connects");
    run(2000);
    CHECK(!session.linkConnected());

    puts("node boots: binary link adopted, seats and thresholds programmed");
    // Its microsecond clock starts 75 s short of wrapping (71.6 min of uptime).
    node::boot(0xFFFFFFFFu - 75000000u);
    run(4000);
    const SfLinkStatus st = host_link.status();
    CHECK(session.linkConnected());
    CHECK(st.transport == SfLinkStatus::TRANSPORT_SFLINK);
    CHECK(st.fw_major == 2 && st.fw_minor == 3 && st.fw_patch == 3);
    CHECK(st.seats_max == 8);
    CHECK(node::frequency(0) == sf::kBandTable[sf::kBandR][0]);
    CHECK(node::frequency(2) == sf::kBandTable[sf::kBandR][2]);
    for (unsigned s = 3; s < 8; ++s) CHECK(node::frequency(s) == 0);
    CHECK(node::enter(0) == session.enterRssi() && node::exit(0) == session.exitRssi());

    puts("retune, global threshold, one pilot's own threshold, pilot count");
    CHECK(session.setSeatFrequency(1, 5800));
    CHECK(session.setThresholds(130, 124));
    CHECK(session.setSeatThresholds(2, 150, 144));
    run(200);
    CHECK(node::frequency(1) == 5800);
    CHECK(node::enter(0) == 130 && node::exit(0) == 124);
    CHECK(node::enter(2) == 150 && node::exit(2) == 144);
    CHECK(session.setPilotCount(5));
    run(200);
    CHECK(node::frequency(1) == 5800 && node::frequency(4) != 0 && node::frequency(5) == 0);
    CHECK(session.setPilotCount(3));
    run(200);
    CHECK(node::frequency(3) == 0);

    puts("levels arrive");
    run(1000);
    CHECK(near(session.seat(0).rssi, 60));
    CHECK(session.seat(1).mhz == 5800);

    puts("a race across the node's clock wrap: 20 laps of 10 s, three pilots");
    pass(0);                        // before the start: must not count
    session.startRace();
    run(500);
    for (int lap = 0; lap <= 20; ++lap) {
        pass(0);
        pass(1);
        pass(2);
        run(7000);
    }
    for (unsigned s = 0; s < 3; ++s) {
        const SeatSnapshot seat = session.seat(s);
        CHECK(seat.laps == 20);
        if (seat.laps != 20) printf("  P%u: %u laps, last %u best %u\n", s + 1, seat.laps, seat.last_lap_ms, seat.best_lap_ms);
        CHECK(near(seat.last_lap_ms, 10000));
        CHECK(near(seat.best_lap_ms, 10000));
        CHECK(seat.peak > 150);
    }
    CHECK(session.totalLaps() == 60);
    uint16_t times[5];
    sf::LapTimer::Window window;
    CHECK(session.lapHistory(0, times, 5, nullptr, &window) == 5);
    CHECK(window.first_lap == 16 && near(times[4], 10000));

    puts("node reboots inside the loss timeout: table restored, laps go on");
    node::boot(0);
    run(8000);
    CHECK(node::frequency(1) == 5800);
    CHECK(node::enter(2) == 150);
    pass(0);
    run(9000);
    pass(0);
    CHECK(session.seat(0).laps == 21);

    puts("node unplugged for 10 s: reported lost, then picked up where it was");
    node::powered = false;
    to_host.clear();
    run(10000);
    CHECK(!session.linkConnected());
    CHECK(session.seat(0).laps == 21);
    node::boot(0);
    run(4000);
    CHECK(session.linkConnected());
    CHECK(node::frequency(1) == 5800 && node::enter(0) == 130 && node::enter(2) == 150);
    pass(1);
    run(9000);
    pass(1);
    CHECK(session.seat(1).laps == 21);

    puts("stop: passes no longer count; ten idle minutes keep the link up");
    session.stopRace();
    run(200);
    pass(1);
    run(9000);
    pass(1);
    CHECK(session.seat(1).laps == 21);
    for (int s = 0; s < 600; ++s) {
        run(1000);
        if (!session.linkConnected()) { CHECK(!"link dropped while idle"); break; }
    }
    CHECK(node::frames_nak == 0);
    CHECK(host_link.status().frames_bad == 0);

    printf(failures ? "%d check(s) FAILED\n" : "compatible: all checks passed\n", failures);
    return failures ? 1 : 0;
}
