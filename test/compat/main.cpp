#include <cstdio>

#include "config/bands.h"
#include "link/sf_link.h"
#include "platform.h"
#include "session/session.h"
#include "settings/settings.h"

// --- the race ----------------------------------------------------------------
namespace {
SfLink host_link;
Session session;
int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { ++failures; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

// Everything both boards do, one millisecond at a time.
void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
        airMillisecond();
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
    CHECK(node::enter(0) == session.thresholds().enter && node::exit(0) == session.thresholds().exit);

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

    puts("a node that only speaks C5MK: found, tuned, raced across the clock wrap");
    node::c5mk_only = true;
    node::powered = false;
    to_host.clear();
    run(5000);
    CHECK(!session.linkConnected());
    node::boot(0xFFFFFFFFu - 75000000u);
    run(6000);
    CHECK(session.linkConnected());
    CHECK(host_link.status().transport == SfLinkStatus::TRANSPORT_C5MK);
    CHECK(node::frequency(1) == 5800 && node::frequency(3) == 0);
    CHECK(near(session.seat(0).rssi, 60));
    CHECK(session.setSeatFrequency(0, 5865));
    run(500);
    CHECK(node::frequency(0) == 5865 && node::frequency(1) == 5800);
    session.startRace();
    run(500);
    for (int lap = 0; lap <= 20; ++lap) {
        pass(0);
        pass(1);
        pass(2);
        run(7000);
    }
    for (unsigned s = 0; s < 3; ++s) {
        CHECK(session.seat(s).laps == 20);
        CHECK(near(session.seat(s).last_lap_ms, 10000));
        CHECK(near(session.seat(s).best_lap_ms, 10000));
    }

    puts("C5MK node reboots inside the loss timeout: laps go on");
    node::boot(0);
    run(8000);
    CHECK(node::frequency(0) == 5865);
    pass(0);
    run(9000);
    pass(0);
    CHECK(session.seat(0).laps == 21);

    printf(failures ? "%d check(s) FAILED\n" : "compatible: all checks passed\n", failures);
    return failures ? 1 : 0;
}
