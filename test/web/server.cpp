// The real web server, session, settings and link on real threads, with the
// real daughterboard code on the other end of a simulated UART.
//
//   server race     55 laps already flown, then runs in real time
//   server fresh    just booted, then runs in real time
//   server threads  every task hammering at once until stdin closes
//                   (built with the thread sanitizer: it fails on any data race)
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "link/sf_link.h"
#include "platform.h"
#include "platform/hal.h"
#include "session/session.h"
#include "settings/settings.h"
#include "web/web_server.h"

namespace {
SfLink host_link;
Session session;
WebServerManager web;

void mainLoopPass() {
    host_link.poll();
    session.update();
    api::BatteryStatus b;
    b.voltage = 3.7f + (hal_millis() % 10) * 0.01f;
    b.percentage = 50;
    web.updateBattery(b);
}

// Simulated time, one thread.
void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
        airMillisecond();
        try { rx_task(rx_arg); } catch (const NoMoreData&) {}
        if (i % 10 == 0) mainLoopPass();
    }
}

// Real time: the air, the link's receive task and the main loop each on their own.
void liveBoard() {
    rx_blocks = true;
    std::thread([] { rx_task(rx_arg); }).detach();
    std::thread([] { for (;; hal_delay_ms(10)) mainLoopPass(); }).detach();
    std::thread([] {
        const auto t0 = std::chrono::steady_clock::now();
        for (int64_t ms = 0;; ++ms) {
            std::this_thread::sleep_until(t0 + std::chrono::milliseconds(ms));
            if (ms % 4000 == 0) pass_at[0] = sim_us + 300000;
            if (ms % 5000 == 0) pass_at[1] = sim_us + 300000;
            airMillisecond();
        }
    }).detach();
}

// What the touchscreen's task calls, as fast as it can.
void touchscreen(unsigned n) {
    session.selectSeat(n % 3);
    session.seat(n % 8);
    uint16_t laps[50];
    session.lapHistory(n % 8, laps, 50);
    session.totalLaps();
    session.thresholds();
    session.seatThresholds(n % 8);
    settings::countdownSeconds();
    settings::pilotsPending();
    settings::askPilotsOnBoot();
    settings::pilotRevision();
    settings::brightness();
    switch (n % 40) {
        case 0: session.startRace(); break;
        case 10: session.setPilotCount(static_cast<uint8_t>(3 + n / 40 % 6)); break;
        case 15: settings::setCountdownSeconds(5); break;
        case 20: session.setSeatThresholds(1, 150, 120, nullptr); break;
        case 25: settings::setBrightness(80); break;
        case 28: session.setThresholds(static_cast<uint8_t>(130 + n / 40 % 20), 110); break;
        case 30: session.bumpSeatFrequency(0, 1); break;
        case 35: session.stopRace(); break;
    }
}
}  // namespace

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "fresh";
    setvbuf(stdout, nullptr, _IOLBF, 0);
    settings::load();
    session.begin();
    session.beginHistory();
    host_link.begin();
    node::boot(0);
    run(4000);
    if (strcmp(mode, "race") == 0) {
        session.startRace();
        run(100);
        for (int lap = 0; lap <= 55; ++lap) {
            for (unsigned s = 0; s < 3; ++s) {
                pass_at[s] = sim_us + 300000;
                run(1000);
            }
            run(2000 + lap * 10);
        }
        run(200000);
    }
    liveBoard();
    web.begin();
    if (strcmp(mode, "threads") != 0) {
        for (;;) hal_delay_ms(1000);
    }
    // Until run.sh closes stdin, once the clients are done.
    std::atomic<bool> done{false};
    std::thread([&] { while (getchar() != EOF) {} done = true; }).detach();
    for (unsigned n = 0; !done; ++n) {
        touchscreen(n);
        hal_delay_ms(1);
    }
    fflush(stdout);
    _Exit(0);  // the board's tasks never end; the sanitizer exits non-zero by itself
}
