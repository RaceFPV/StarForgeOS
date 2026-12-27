// LilyGo T-Energy: the documented 4.0 pin map must not drift.
#define BOARD_T_ENERGY 1

#include "board_pin_checks.h"

void test_board_pins_esp32_s3_t_energy(void) {
    TEST_ASSERT_EQUAL_INT(5, C5_LINK_TX_PIN);
    TEST_ASSERT_EQUAL_INT(6, C5_LINK_RX_PIN);
    TEST_ASSERT_EQUAL_INT(7, C5_RESET_PIN);
    TEST_ASSERT_EQUAL_INT(4, C5_BOOT_PIN);
    assert_c5_link_pins(48);
    const int taken[] = {3};
    assert_no_collision_with(taken, (int)(sizeof taken / sizeof taken[0]));
    TEST_ASSERT_EQUAL_INT(0, ENABLE_LCD_UI);
    TEST_ASSERT_EQUAL_INT(1, ENABLE_BATTERY_MONITOR);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_POWER_BUTTON);
}
