// Waveshare ESP32-S3-Touch-LCD-2: the documented 4.0 pin map must not drift.
#define BOARD_ESP32_S3_TOUCH 1

#include "board_pin_checks.h"

void test_board_pins_esp32_s3_touch(void) {
    TEST_ASSERT_EQUAL_INT(43, C5_LINK_TX_PIN);
    TEST_ASSERT_EQUAL_INT(44, C5_LINK_RX_PIN);
    TEST_ASSERT_EQUAL_INT(17, C5_RESET_PIN);
    TEST_ASSERT_EQUAL_INT(18, C5_BOOT_PIN);
    assert_c5_link_pins(48);
    const int taken[] = {1, 38, 39, 40, 42, 45, 47, 48, 5, 0};
    assert_no_collision_with(taken, (int)(sizeof taken / sizeof taken[0]));
    TEST_ASSERT_EQUAL_INT(1, ENABLE_LCD_UI);
    TEST_ASSERT_EQUAL_INT(1, ENABLE_BATTERY_MONITOR);
    TEST_ASSERT_EQUAL_INT(1, ENABLE_POWER_BUTTON);
}
