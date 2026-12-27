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
    // LCD panel pins (moved out of lcd_ui.cpp at 4.0)
    TEST_ASSERT_EQUAL_INT(38, LCD_PANEL_MOSI);
    TEST_ASSERT_EQUAL_INT(40, LCD_PANEL_MISO);
    TEST_ASSERT_EQUAL_INT(39, LCD_PANEL_SCLK);
    TEST_ASSERT_EQUAL_INT(45, LCD_PANEL_CS);
    TEST_ASSERT_EQUAL_INT(42, LCD_PANEL_DC);
    TEST_ASSERT_EQUAL_INT(80000000, LCD_PANEL_HZ);
    TEST_ASSERT_EQUAL_INT(1, LCD_PANEL_INVERT);
}
