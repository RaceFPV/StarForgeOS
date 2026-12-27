// The RSSI Kalman filter (src/filters/kalman.h), pinned with the numbers
// TimingCore actually configures: Q = RSSI_FILTER_Q * 0.01 = 20,
// R = RSSI_FILTER_R * 0.0001 = 0.004. The expected values below come from the
// gain the filter computes (K = predCov / (predCov + Q)), not from a guess, so
// a change to the update equations shows up here.
#include <unity.h>

#include <math.h>

#include "filters/kalman.h"

namespace {

// What TimingCore::begin() sets up.
KalmanFilter firmwareFilter() {
  KalmanFilter f;
  f.setMeasurementNoise(20.0f);
  f.setProcessNoise(0.004f);
  return f;
}

}  // namespace

void test_kalman_first_sample_passes_through(void) {
  KalmanFilter f;
  TEST_ASSERT_TRUE(isnan(f.lastMeasurement()));  // uninitialised state
  TEST_ASSERT_EQUAL_FLOAT(120.0f, f.filter(120));
  TEST_ASSERT_EQUAL_FLOAT(120.0f, f.lastMeasurement());
}

void test_kalman_defaults_smooth_a_step(void) {
  KalmanFilter f;  // R = Q = 1
  TEST_ASSERT_EQUAL_FLOAT(100.0f, f.filter(100));
  // K = (1 + 1) / (1 + 1 + 1) = 2/3 on the second sample.
  const float second = f.filter(200);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 166.6667f, second);
  float v = second;
  for (int i = 0; i < 40; ++i) v = f.filter(200);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 200.0f, v);
}

void test_kalman_firmware_gains_half_step_then_settle(void) {
  KalmanFilter f = firmwareFilter();
  TEST_ASSERT_EQUAL_FLOAT(100.0f, f.filter(100));
  // cov = Q = 20, predCov = 20.004, K = 0.50005: half the step on the first
  // sample after the step.
  const float second = f.filter(200);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 150.0f, second);
  float v = second;
  for (int i = 0; i < 14; ++i) v = f.filter(200);
  TEST_ASSERT_TRUE(v > 190.0f);    // 193.8 after 15 samples in total
  TEST_ASSERT_TRUE(v <= 200.0f);   // and it never overshoots
}

// One bad sample must not move the estimate as far as the sample did, and the
// next good sample must pull it back.
void test_kalman_single_spike_is_damped_then_recovers(void) {
  KalmanFilter f = firmwareFilter();
  for (int i = 0; i < 20; ++i) f.filter(100);
  const float before = f.lastMeasurement();
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, before);

  // Steady-state gain is ~0.014 by then, so a 155-count spike costs 7.5 counts.
  const float spiked = f.filter(255);
  TEST_ASSERT_TRUE(spiked > before);
  TEST_ASSERT_TRUE(spiked < 110.0f);

  const float recovered = f.filter(100);
  TEST_ASSERT_TRUE(recovered < spiked);

  for (int i = 0; i < 19; ++i) f.filter(100);
  TEST_ASSERT_FLOAT_WITHIN(5.0f, 100.0f, f.lastMeasurement());  // 103.7
}

// Q is the trust in the measurement: a small Q follows a step harder than a
// large one.
void test_kalman_noise_settings_control_the_gain(void) {
  KalmanFilter trusty;
  trusty.setMeasurementNoise(0.001f);
  trusty.setProcessNoise(0.004f);
  trusty.filter(100);
  TEST_ASSERT_TRUE(trusty.filter(200) > 180.0f);  // 183.3

  KalmanFilter doubter;
  doubter.setMeasurementNoise(5000.0f);
  doubter.setProcessNoise(0.004f);
  for (int i = 0; i < 30; ++i) doubter.filter(100);
  const float moved = doubter.filter(200);
  TEST_ASSERT_TRUE(moved > 100.0f);
  TEST_ASSERT_TRUE(moved < 110.0f);  // 103.2
}

void test_kalman_zero_input_is_a_valid_measurement(void) {
  KalmanFilter f = firmwareFilter();
  TEST_ASSERT_EQUAL_FLOAT(0.0f, f.filter(0));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, f.filter(0));
  // 0 is data, not "no data": the estimate moves towards the next sample.
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 33.333f, f.filter(100));
}
