// ESP32-S3-DevKitC-1: the documented 4.0 pin map must not drift.
#define BOARD_ESP32_S3_DEVKITC 1

#include "board_pin_checks.h"

void test_board_pins_esp32_s3_devkit(void) {
    TEST_ASSERT_EQUAL_INT(11, C5_LINK_TX_PIN);
    TEST_ASSERT_EQUAL_INT(12, C5_LINK_RX_PIN);
    TEST_ASSERT_EQUAL_INT(10, C5_RESET_PIN);
    TEST_ASSERT_EQUAL_INT(4, C5_BOOT_PIN);
    assert_c5_link_pins(48);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_LCD_UI);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_BATTERY_MONITOR);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_POWER_BUTTON);
}
