// ESP32 DevKit: the documented 4.0 pin map must not drift.
/* generic ESP32: no board macro */

#include "board_pin_checks.h"

void test_board_pins_esp32dev(void) {
    TEST_ASSERT_EQUAL_INT(23, C5_LINK_TX_PIN);
    TEST_ASSERT_EQUAL_INT(18, C5_LINK_RX_PIN);
    TEST_ASSERT_EQUAL_INT(5, C5_RESET_PIN);
    TEST_ASSERT_EQUAL_INT(4, C5_BOOT_PIN);
    assert_c5_link_pins(39);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_LCD_UI);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_BATTERY_MONITOR);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_POWER_BUTTON);
}
