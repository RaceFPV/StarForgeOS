#include <unity.h>

#include "link/seat_health.h"

void test_seat_level_one_means_untuned(void) {
    TEST_ASSERT_TRUE(sf::seatIsUntuned(1));
    TEST_ASSERT_TRUE(sf::seatIsUntuned(0));
    TEST_ASSERT_FALSE(sf::seatIsUntuned(2));      // the smallest real reading
    TEST_ASSERT_FALSE(sf::seatIsUntuned(118));    // this receiver's idle floor
}

void test_seat_all_untuned(void) {
    const uint8_t all_off[4] = {1, 1, 1, 1};
    TEST_ASSERT_TRUE(sf::allSeatsUntuned(all_off, 4));

    const uint8_t one_live[4] = {1, 1, 118, 1};
    TEST_ASSERT_FALSE(sf::allSeatsUntuned(one_live, 4));

    const uint8_t quiet_but_tuned[3] = {115, 118, 121};
    TEST_ASSERT_FALSE(sf::allSeatsUntuned(quiet_but_tuned, 3));
}

void test_seat_all_untuned_edge_cases(void) {
    const uint8_t any[2] = {1, 1};
    TEST_ASSERT_FALSE(sf::allSeatsUntuned(any, 0));      // no seats
    TEST_ASSERT_FALSE(sf::allSeatsUntuned(nullptr, 4));  // no data
    TEST_ASSERT_TRUE(sf::allSeatsUntuned(any, 1));       // single seat
}
