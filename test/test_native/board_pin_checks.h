// Shared assertions for the per-board pin tests.
//
// One translation unit per board: the test file defines its board macro, then
// includes this header (which pulls config.h with that macro in effect). Each
// board must have four distinct C5 link pins inside its SoC's GPIO range, and
// none of them may overlap a pin the board already uses (LCD, touch, battery,
// button, USB detect).
#pragma once

#include <unity.h>

#include "config/config.h"

static inline void assert_c5_link_pins(int max_gpio) {
    const int p[4] = {C5_LINK_TX_PIN, C5_LINK_RX_PIN, C5_RESET_PIN, C5_BOOT_PIN};
    for (int i = 0; i < 4; ++i) {
        TEST_ASSERT_GREATER_OR_EQUAL_INT(0, p[i]);
        TEST_ASSERT_LESS_OR_EQUAL_INT(max_gpio, p[i]);
    }
    for (int i = 0; i < 4; ++i) {
        for (int j = i + 1; j < 4; ++j) {
            TEST_ASSERT_NOT_EQUAL_MESSAGE(p[i], p[j], "two C5 link pins share a GPIO");
        }
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(115200, C5_LINK_BAUD);
    TEST_ASSERT_TRUE(RSSI_HISTORY_SIZE > 0);
    TEST_ASSERT_LESS_OR_EQUAL_INT(10000, RSSI_HISTORY_SIZE);
}

static inline void assert_no_collision_with(const int* taken, int n) {
    const int p[4] = {C5_LINK_TX_PIN, C5_LINK_RX_PIN, C5_RESET_PIN, C5_BOOT_PIN};
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < 4; ++j) {
            TEST_ASSERT_NOT_EQUAL_MESSAGE(taken[i], p[j], "C5 link pin collides with a board pin");
        }
    }
}
