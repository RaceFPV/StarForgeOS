// JC2432W328C (CYD): the documented 4.0 pin map must not drift.
#define BOARD_JC2432W328C 1

#include "board_pin_checks.h"

void test_board_pins_jc2432w328c(void) {
    TEST_ASSERT_EQUAL_INT(16, C5_LINK_TX_PIN);
    TEST_ASSERT_EQUAL_INT(17, C5_LINK_RX_PIN);
    TEST_ASSERT_EQUAL_INT(4, C5_RESET_PIN);
    TEST_ASSERT_EQUAL_INT(21, C5_BOOT_PIN);
    assert_c5_link_pins(39);
    const int taken[] = {13, 14, 12, 15, 2, 27, 33, 32, 25, 34, 22};
    assert_no_collision_with(taken, (int)(sizeof taken / sizeof taken[0]));
    TEST_ASSERT_EQUAL_INT(1, ENABLE_LCD_UI);
    TEST_ASSERT_EQUAL_INT(1, ENABLE_BATTERY_MONITOR);
    TEST_ASSERT_EQUAL_INT(0, ENABLE_POWER_BUTTON);
    // LCD panel pins (moved out of lcd_ui.cpp at 4.0)
    TEST_ASSERT_EQUAL_INT(13, LCD_PANEL_MOSI);
    TEST_ASSERT_EQUAL_INT(12, LCD_PANEL_MISO);
    TEST_ASSERT_EQUAL_INT(14, LCD_PANEL_SCLK);
    TEST_ASSERT_EQUAL_INT(15, LCD_PANEL_CS);
    TEST_ASSERT_EQUAL_INT(2, LCD_PANEL_DC);
    TEST_ASSERT_EQUAL_INT(40000000, LCD_PANEL_HZ);
    TEST_ASSERT_EQUAL_INT(0, LCD_PANEL_INVERT);
}
