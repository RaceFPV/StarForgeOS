#include <unity.h>

#include "config/settings_rules.h"
#include "web/calibration.h"

void test_settings_stored_pair_passes_through(void) {
  const sf::StoredThresholds t = sf::resolveThresholds(128, 122, 120, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(128, t.enter);
  TEST_ASSERT_EQUAL_UINT8(122, t.exit);
}

void test_settings_legacy_threshold_migrates(void) {
  // A v1 board: only `threshold` was ever written.
  sf::StoredThresholds t = sf::resolveThresholds(0, 0, 120, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(120, t.enter);
  TEST_ASSERT_EQUAL_UINT8(100, t.exit);

  t = sf::resolveThresholds(0, 0, 21, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(21, t.enter);
  TEST_ASSERT_EQUAL_UINT8(1, t.exit);

  // Too low to subtract from: exit equals enter rather than wrapping to 246.
  t = sf::resolveThresholds(0, 0, 10, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(10, t.enter);
  TEST_ASSERT_EQUAL_UINT8(10, t.exit);

  t = sf::resolveThresholds(0, 0, 20, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(20, t.exit);
}

void test_settings_missing_halves_fall_back_to_defaults(void) {
  sf::StoredThresholds t = sf::resolveThresholds(0, 0, 0, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(120, t.enter);  // ENTER_RSSI
  TEST_ASSERT_EQUAL_UINT8(100, t.exit);   // EXIT_RSSI

  // A zero in one half is still "not set", not "threshold 0".
  t = sf::resolveThresholds(0, 118, 120, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(120, t.enter);
  TEST_ASSERT_EQUAL_UINT8(118, t.exit);

  t = sf::resolveThresholds(130, 0, 120, 120, 100);
  TEST_ASSERT_EQUAL_UINT8(130, t.enter);
  TEST_ASSERT_EQUAL_UINT8(100, t.exit);
}

void test_settings_legacy_byte_still_written(void) {
  // saveSettings() keeps the v1 key readable by an older build.
  TEST_ASSERT_EQUAL_UINT8(128, sf::legacyThresholdByte(128));
}

void test_settings_single_threshold_derives_exit(void) {
  // One number for the user: enter = threshold, exit = threshold - kExitGap.
  sf::StoredThresholds t = sf::thresholdsFromEnter(128);
  TEST_ASSERT_EQUAL_UINT8(128, t.enter);
  TEST_ASSERT_EQUAL_UINT8(122, t.exit);

  t = sf::thresholdsFromEnter(120);
  TEST_ASSERT_EQUAL_UINT8(120, t.enter);
  TEST_ASSERT_EQUAL_UINT8(114, t.exit);

  // Calibration must produce the pair the same ENTER derives (bench floor 121
  // -> 131/125), or the single knob and "Measure noise floor" disagree.
  const sf::ThresholdPair c = sf::deriveThresholds(121);
  t = sf::thresholdsFromEnter(c.enter);
  TEST_ASSERT_EQUAL_UINT8(c.exit, t.exit);

  // Low values never wrap: at or below the gap the exit is 0 (the UI and the
  // API refuse anything below kMinThreshold).
  t = sf::thresholdsFromEnter(6);
  TEST_ASSERT_EQUAL_UINT8(0, t.exit);
  t = sf::thresholdsFromEnter(0);
  TEST_ASSERT_EQUAL_UINT8(0, t.exit);
  TEST_ASSERT_EQUAL_UINT8(7, sf::kMinThreshold);
}
