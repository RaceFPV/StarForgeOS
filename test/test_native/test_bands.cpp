#include <string.h>

#include <unity.h>

#include "config/bands.h"

void test_bands_shape(void) {
    TEST_ASSERT_EQUAL_UINT8(6, sf::kBandCount);
    TEST_ASSERT_EQUAL_UINT8(8, sf::kChannelsPerBand);
    for (uint8_t b = 0; b < sf::kBandCount; ++b) {
        for (uint8_t c = 0; c < sf::kChannelsPerBand; ++c) {
            const uint16_t f = sf::kBandTable[b][c];
            TEST_ASSERT_GREATER_OR_EQUAL_UINT16(5300, f);
            TEST_ASSERT_LESS_OR_EQUAL_UINT16(6000, f);
        }
    }
}

void test_bands_raceband_exact(void) {
    static const uint16_t kExpected[8] = {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917};
    for (uint8_t i = 0; i < 8; ++i) {
        TEST_ASSERT_EQUAL_UINT16(kExpected[i], sf::kBandTable[sf::kBandR][i]);
        TEST_ASSERT_EQUAL_INT(i, sf::racebandIndex(kExpected[i]));
        TEST_ASSERT_TRUE(sf::isRaceband(kExpected[i]));
    }
    TEST_ASSERT_EQUAL_INT(-1, sf::racebandIndex(5865));
    TEST_ASSERT_FALSE(sf::isRaceband(5865));
}

void test_bands_lookup_roundtrip(void) {
    for (uint8_t b = 0; b < sf::kBandCount; ++b) {
        for (uint8_t c = 0; c < sf::kChannelsPerBand; ++c) {
            const uint16_t f = sf::kBandTable[b][c];
            uint8_t gb = 99, gc = 99;
            sf::mhzToBandChannel(f, gb, gc);
            TEST_ASSERT_EQUAL_UINT16(f, sf::bandChannelToMhz(gb, gc));
        }
    }
}

void test_bands_nearest_and_validation(void) {
    uint8_t b = 0, c = 0;
    sf::mhzToBandChannel(5658, b, c);
    TEST_ASSERT_EQUAL_UINT8(sf::kBandR, b);
    TEST_ASSERT_EQUAL_UINT8(0, c);

    // Out of range falls back to A1 rather than reading past the table.
    TEST_ASSERT_EQUAL_UINT16(5865, sf::bandChannelToMhz(6, 0));
    TEST_ASSERT_EQUAL_UINT16(5865, sf::bandChannelToMhz(0, 8));
    TEST_ASSERT_EQUAL_UINT16(9999, sf::bandChannelToMhz(9, 9, 9999));
}

void test_bands_step_wraps(void) {
    TEST_ASSERT_EQUAL_UINT16(5695, sf::stepRaceband(5658, +1));
    TEST_ASSERT_EQUAL_UINT16(5917, sf::stepRaceband(5658, -1));   // wraps back
    TEST_ASSERT_EQUAL_UINT16(5658, sf::stepRaceband(5917, +1));   // wraps forward
    TEST_ASSERT_EQUAL_UINT16(5695, sf::stepRaceband(5658, 0));    // 0 means +1
}

void test_bands_step_from_off_raceband(void) {
    // 5865 (A1) is nearest to Raceband 5880 (R7); stepping up lands on 5917 (R8).
    TEST_ASSERT_EQUAL_UINT16(5917, sf::stepRaceband(5865, +1));
    // ...and stepping down from 5880 goes to 5843 (R6).
    TEST_ASSERT_EQUAL_UINT16(5843, sf::stepRaceband(5865, -1));
}

void test_bands_names(void) {
    // The whole string, not just [0]: indexing into a packed "ABEFRL"
    // returns "EFRL" for band E, and name[0] cannot tell the difference.
    const char* kExpected = "ABEFRL";
    for (uint8_t b = 0; b < sf::kBandCount; ++b) {
        TEST_ASSERT_EQUAL_size_t(1, strlen(sf::bandName(b)));
        TEST_ASSERT_EQUAL_CHAR(kExpected[b], sf::bandName(b)[0]);
    }
    TEST_ASSERT_EQUAL_STRING("?", sf::bandName(sf::kBandCount));
}
