#include <unity.h>

#include "session/lap_timer.h"

// Crossings are microseconds on the node's clock.
static constexpr uint32_t kMs = 1000;
static constexpr uint32_t kMinLap = 3000;

void test_lap_first_crossing_is_not_a_lap(void) {
    sf::LapTimer t;
    uint16_t ms = 0;
    TEST_ASSERT_FALSE(t.onCrossing(5000 * kMs, true, kMinLap, &ms));
    TEST_ASSERT_EQUAL_UINT16(0, t.laps());
    TEST_ASSERT_EQUAL_UINT32(5000 * kMs, t.lastEnterUs());
}

void test_lap_second_crossing_records_delta(void) {
    sf::LapTimer t;
    uint16_t ms = 0;
    t.onCrossing(1000 * kMs, true, kMinLap);
    TEST_ASSERT_TRUE(t.onCrossing(7000 * kMs, true, kMinLap, &ms));
    TEST_ASSERT_EQUAL_UINT16(6000, ms);
    TEST_ASSERT_EQUAL_UINT16(1, t.laps());
    TEST_ASSERT_EQUAL_UINT16(6000, t.lastMs());
    TEST_ASSERT_EQUAL_UINT16(6000, t.bestMs());
}

void test_lap_bounce_below_minimum_is_ignored(void) {
    sf::LapTimer t;
    t.onCrossing(1000 * kMs, true, kMinLap);
    // 1 s later: a bounce, not a lap.
    TEST_ASSERT_FALSE(t.onCrossing(2000 * kMs, true, kMinLap));
    TEST_ASSERT_EQUAL_UINT16(0, t.laps());
    // ...but the reference moved, so the next real lap is measured from it.
    uint16_t ms = 0;
    TEST_ASSERT_TRUE(t.onCrossing(6000 * kMs, true, kMinLap, &ms));
    TEST_ASSERT_EQUAL_UINT16(5000, ms);
}

void test_lap_best_tracks_minimum(void) {
    sf::LapTimer t;
    t.onCrossing(1000 * kMs, true, kMinLap);
    t.onCrossing(9000 * kMs, true, kMinLap);    // 8 s
    TEST_ASSERT_EQUAL_UINT16(8000, t.bestMs());
    t.onCrossing(15000 * kMs, true, kMinLap);   // 6 s, faster
    TEST_ASSERT_EQUAL_UINT16(6000, t.lastMs());
    TEST_ASSERT_EQUAL_UINT16(6000, t.bestMs());
    t.onCrossing(26000 * kMs, true, kMinLap);   // 11 s, slower: best unchanged
    TEST_ASSERT_EQUAL_UINT16(11000, t.lastMs());
    TEST_ASSERT_EQUAL_UINT16(6000, t.bestMs());
    TEST_ASSERT_EQUAL_UINT16(3, t.laps());
}

void test_lap_not_armed_ignores_crossings(void) {
    sf::LapTimer t;
    // A pass before the start belongs to no lap and must not seed the baseline.
    TEST_ASSERT_FALSE(t.onCrossing(1000 * kMs, false, kMinLap));
    TEST_ASSERT_EQUAL_UINT16(0, t.laps());
    TEST_ASSERT_EQUAL_UINT32(0, t.lastEnterUs());
    // First armed crossing starts the clock, as Session does on arm.
    TEST_ASSERT_FALSE(t.onCrossing(9000 * kMs, true, kMinLap));
    uint16_t ms = 0;
    TEST_ASSERT_TRUE(t.onCrossing(16000 * kMs, true, kMinLap, &ms));
    TEST_ASSERT_EQUAL_UINT16(7000, ms);
}

void test_lap_out_of_order_crossing_is_ignored(void) {
    sf::LapTimer t;
    t.onCrossing(10000 * kMs, true, kMinLap);
    TEST_ASSERT_FALSE(t.onCrossing(5000 * kMs, true, kMinLap));   // older
    TEST_ASSERT_EQUAL_UINT32(10000 * kMs, t.lastEnterUs());       // never rewinds
    TEST_ASSERT_EQUAL_UINT16(0, t.laps());
}

void test_lap_history_is_oldest_first(void) {
    sf::LapTimer t;
    t.record(1000);
    t.record(2000);
    t.record(3000);
    uint16_t out[4] = {};
    TEST_ASSERT_EQUAL_UINT8(3, t.history(out, 4));
    TEST_ASSERT_EQUAL_UINT16(1000, out[0]);
    TEST_ASSERT_EQUAL_UINT16(2000, out[1]);
    TEST_ASSERT_EQUAL_UINT16(3000, out[2]);
    // A smaller request drops the oldest entries, never the lap just flown.
    TEST_ASSERT_EQUAL_UINT8(2, t.history(out, 2));
    TEST_ASSERT_EQUAL_UINT16(2000, out[0]);
    TEST_ASSERT_EQUAL_UINT16(3000, out[1]);
}

void test_lap_history_wraps(void) {
    sf::LapTimer t;
    const uint16_t n = sf::LapTimer::kHistory + 5;
    for (uint16_t i = 0; i < n; ++i) t.record(static_cast<uint16_t>(100 + i));
    uint16_t out[sf::LapTimer::kHistory] = {};
    const uint8_t got = t.history(out, sf::LapTimer::kHistory);
    TEST_ASSERT_EQUAL_UINT8(sf::LapTimer::kHistory, got);
    // Oldest surviving entry is n - kHistory; newest is n - 1.
    TEST_ASSERT_EQUAL_UINT16(static_cast<uint16_t>(100 + (n - sf::LapTimer::kHistory)), out[0]);
    TEST_ASSERT_EQUAL_UINT16(static_cast<uint16_t>(100 + n - 1), out[got - 1]);
}

void test_lap_reset_clears_everything(void) {
    sf::LapTimer t;
    t.onCrossing(0, true, kMinLap);
    t.onCrossing(9000 * kMs, true, kMinLap);
    t.reset();
    TEST_ASSERT_EQUAL_UINT16(0, t.laps());
    TEST_ASSERT_EQUAL_UINT16(0, t.bestMs());
    TEST_ASSERT_EQUAL_UINT16(0, t.lastMs());
    TEST_ASSERT_EQUAL_UINT32(0, t.lastEnterUs());
    uint16_t out[4];
    TEST_ASSERT_EQUAL_UINT8(0, t.history(out, 4));
}

void test_lap_clamps_long_gap(void) {
    sf::LapTimer t;
    t.onCrossing(1000 * kMs, true, kMinLap);
    uint16_t ms = 0;
    // 120 s gap exceeds uint16 milliseconds: clamped, not wrapped.
    TEST_ASSERT_TRUE(t.onCrossing(121000 * kMs, true, kMinLap, &ms));
    TEST_ASSERT_EQUAL_UINT16(65535, ms);
}

// Each recorded lap keeps the peak the seat reported at that crossing, in the
// same order as history() (the export and /api/laps show a peak per lap).
void test_lap_peak_is_recorded_with_the_lap(void) {
    sf::LapTimer t;
    t.onCrossing(1000 * kMs, true, kMinLap, nullptr, 150);   // first pass: clock only
    t.onCrossing(7000 * kMs, true, kMinLap, nullptr, 205);
    t.onCrossing(13000 * kMs, true, kMinLap, nullptr, 190);
    t.record(5500, 88);   // a directly recorded lap (no crossing) keeps its peak too

    uint16_t ms[8] = {0};
    uint8_t pk[8] = {0};
    TEST_ASSERT_EQUAL_UINT8(3, t.history(ms, 8, pk));
    TEST_ASSERT_EQUAL_UINT16(6000, ms[0]);
    TEST_ASSERT_EQUAL_UINT8(205, pk[0]);
    TEST_ASSERT_EQUAL_UINT8(190, pk[1]);
    TEST_ASSERT_EQUAL_UINT8(88, pk[2]);

    // A lap recorded without a peak reports 0, not a stale neighbour.
    sf::LapTimer z;
    z.onCrossing(1000 * kMs, true, kMinLap);
    z.onCrossing(5000 * kMs, true, kMinLap);
    uint16_t zm[4] = {0};
    uint8_t zp[4] = {9, 9, 9, 9};
    TEST_ASSERT_EQUAL_UINT8(1, z.history(zm, 4, zp));
    TEST_ASSERT_EQUAL_UINT8(0, zp[0]);
}

void test_lap_rebase_lets_a_rebooted_node_clock_count_again(void) {
    sf::LapTimer t;
    uint16_t ms = 0;
    t.onCrossing(60000 * kMs, true, kMinLap);                          // baseline at 60 s
    TEST_ASSERT_TRUE(t.onCrossing(66000 * kMs, true, kMinLap, &ms));   // 6.0 s lap
    // The node rebooted; its next crossing is "earlier" than the baseline.
    TEST_ASSERT_FALSE(t.onCrossing(1000 * kMs, true, kMinLap, &ms));
    t.rebase();
    TEST_ASSERT_FALSE(t.onCrossing(2000 * kMs, true, kMinLap, &ms));   // new baseline
    TEST_ASSERT_TRUE(t.onCrossing(9000 * kMs, true, kMinLap, &ms));    // 7.0 s lap
    TEST_ASSERT_EQUAL_UINT16(7000, ms);
    TEST_ASSERT_EQUAL_UINT16(2, t.laps());                            // history survived
    TEST_ASSERT_EQUAL_UINT16(6000, t.bestMs());
}

// The node's clock is 32 bits of microseconds: it wraps every 71.6 minutes, and
// every lap after the wrap used to be dropped as "out of order".
void test_lap_survives_the_node_clock_wrap(void) {
    sf::LapTimer t;
    const uint32_t before = 0xFFFFFFFFu - 5000000u;   // 5 s before the wrap
    uint16_t ms = 0;
    TEST_ASSERT_FALSE(t.onCrossing(before, true, 3000));
    TEST_ASSERT_TRUE(t.onCrossing(before + 20000000u, true, 3000, &ms));
    TEST_ASSERT_EQUAL_UINT16(20000, ms);
    TEST_ASSERT_TRUE(t.onCrossing(before + 41000000u, true, 3000, &ms));
    TEST_ASSERT_EQUAL_UINT16(21000, ms);
    // A late duplicate from before the wrap still counts for nothing.
    TEST_ASSERT_FALSE(t.onCrossing(before, true, 3000));
    TEST_ASSERT_EQUAL_UINT16(2, t.laps());
}

// Asking for fewer laps than there are answers the newest, and says where they
// sit in the race.
void test_lap_history_window(void) {
    sf::LapTimer t;
    for (uint16_t i = 1; i <= 70; ++i) t.record(i * 100, (uint8_t)i);
    uint16_t ms[5] = {0};
    uint8_t pk[5] = {0};
    sf::LapTimer::Window w;
    TEST_ASSERT_EQUAL_UINT8(5, t.history(ms, 5, pk, &w));
    TEST_ASSERT_EQUAL_UINT16(6600, ms[0]);
    TEST_ASSERT_EQUAL_UINT16(7000, ms[4]);
    TEST_ASSERT_EQUAL_UINT8(70, pk[4]);
    TEST_ASSERT_EQUAL_UINT16(66, w.first_lap);
    TEST_ASSERT_EQUAL_UINT32(65u * 66u / 2u * 100u, w.before_ms);   // laps 1..65

    sf::LapTimer empty;
    TEST_ASSERT_EQUAL_UINT8(0, empty.history(ms, 5, pk, &w));
    TEST_ASSERT_EQUAL_UINT16(1, w.first_lap);
    TEST_ASSERT_EQUAL_UINT32(0, w.before_ms);
}
