#include <unity.h>

#include "hardware/battery_math.h"

void test_battery_adc_maps_with_the_divider(void) {
  // 3:1 divider (the S3-touch): 4.2 V at the cell is 1.4 V at the pin,
  // 1.4/3.3*4095 = 1737 counts.
  TEST_ASSERT_EQUAL_INT(41, battery::adcToDeciVolts(1737, 3, 0));
  // 2:1 divider (JC2432W328C): 2048 counts is half of 6.6 V.
  TEST_ASSERT_EQUAL_INT(33, battery::adcToDeciVolts(2048, 2, 0));
  // Full scale and zero.
  TEST_ASSERT_EQUAL_INT(66, battery::adcToDeciVolts(4095, 2, 0));
  TEST_ASSERT_EQUAL_INT(0, battery::adcToDeciVolts(0, 2, 0));
}

void test_battery_offset_is_applied_and_clamped(void) {
  // T-Energy's +2 offset (0.2 V) and the guard against a negative result.
  TEST_ASSERT_EQUAL_INT(35, battery::adcToDeciVolts(2048, 2, 2));
  TEST_ASSERT_EQUAL_INT(2, battery::adcToDeciVolts(0, 2, 2));
  TEST_ASSERT_EQUAL_INT(0, battery::adcToDeciVolts(0, 2, -5));
  // A zero divider is a misconfiguration, not a divide-by-zero: it is treated
  // as 1:1, so 2048 counts is 1.6 V.
  TEST_ASSERT_EQUAL_INT(16, battery::adcToDeciVolts(2048, 0, 0));
}

void test_battery_percentage_is_linear_and_clamped(void) {
  TEST_ASSERT_EQUAL_UINT8(100, battery::percentage(4.2f, 3.0f, 4.2f));
  TEST_ASSERT_EQUAL_UINT8(100, battery::percentage(4.5f, 3.0f, 4.2f));
  TEST_ASSERT_EQUAL_UINT8(0, battery::percentage(3.0f, 3.0f, 4.2f));
  TEST_ASSERT_EQUAL_UINT8(0, battery::percentage(2.5f, 3.0f, 4.2f));
  TEST_ASSERT_EQUAL_UINT8(50, battery::percentage(3.6f, 3.0f, 4.2f));
  TEST_ASSERT_EQUAL_UINT8(25, battery::percentage(3.3f, 3.0f, 4.2f));
  // Degenerate bounds answer 0 instead of dividing by zero.
  TEST_ASSERT_EQUAL_UINT8(0, battery::percentage(3.6f, 4.2f, 4.2f));
}
