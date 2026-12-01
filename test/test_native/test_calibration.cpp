#include <unity.h>

#include "web/calibration.h"

void test_calibration_typical_floor(void) {
    // The measured floor on the bench (nothing transmitting).
    const sf::ThresholdPair p = sf::deriveThresholds(121);
    TEST_ASSERT_EQUAL_UINT8(131, p.enter);
    TEST_ASSERT_EQUAL_UINT8(125, p.exit);
    TEST_ASSERT_FALSE(p.floor_high);
}

void test_calibration_quiet_floor(void) {
    const sf::ThresholdPair p = sf::deriveThresholds(0);
    TEST_ASSERT_EQUAL_UINT8(10, p.enter);
    TEST_ASSERT_EQUAL_UINT8(4, p.exit);
}

void test_calibration_high_floor_warns(void) {
    // 138/132 is what a measurement taken while a VTX was on produced.
    const sf::ThresholdPair p = sf::deriveThresholds(128);
    TEST_ASSERT_EQUAL_UINT8(138, p.enter);
    TEST_ASSERT_EQUAL_UINT8(132, p.exit);
    TEST_ASSERT_TRUE(p.floor_high);
}

void test_calibration_saturates_without_overflow(void) {
    const sf::ThresholdPair a = sf::deriveThresholds(250);
    TEST_ASSERT_EQUAL_UINT8(255, a.enter);
    TEST_ASSERT_EQUAL_UINT8(253, a.exit);
    TEST_ASSERT_TRUE(a.floor_high);

    // Worst case for the uint8_t arithmetic the old code used: 255 + 10.
    const sf::ThresholdPair b = sf::deriveThresholds(255);
    TEST_ASSERT_EQUAL_UINT8(255, b.enter);
    TEST_ASSERT_EQUAL_UINT8(253, b.exit);
}

void test_calibration_always_has_hysteresis(void) {
    for (uint16_t floor = 0; floor <= 255; ++floor) {
        const sf::ThresholdPair p = sf::deriveThresholds(floor);
        TEST_ASSERT_TRUE(p.exit < p.enter);
        TEST_ASSERT_TRUE(p.enter - p.exit >= sf::kHysteresis);
        // And the pair must sit above the floor it was derived from.
        TEST_ASSERT_TRUE(p.enter > floor || p.enter == 255);
    }
}
