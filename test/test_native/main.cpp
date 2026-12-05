// PlatformIO's unity runner does not synthesise a main() on the native
// platform, so the suite provides one. Add each new test file's cases here.
#include <unity.h>

void test_bands_shape(void);
void test_bands_raceband_exact(void);
void test_bands_lookup_roundtrip(void);
void test_bands_nearest_and_validation(void);
void test_bands_step_wraps(void);
void test_bands_step_from_off_raceband(void);
void test_bands_names(void);

void test_lap_first_crossing_is_not_a_lap(void);
void test_lap_second_crossing_records_delta(void);
void test_lap_bounce_below_minimum_is_ignored(void);
void test_lap_best_tracks_minimum(void);
void test_lap_not_armed_ignores_crossings(void);
void test_lap_out_of_order_crossing_is_ignored(void);
void test_lap_history_is_oldest_first(void);
void test_lap_history_wraps(void);
void test_lap_reset_clears_everything(void);
void test_lap_clamps_long_gap(void);

void test_calibration_typical_floor(void);
void test_calibration_quiet_floor(void);
void test_calibration_high_floor_warns(void);
void test_calibration_saturates_without_overflow(void);
void test_calibration_always_has_hysteresis(void);

void test_seat_level_one_means_untuned(void);
void test_seat_all_untuned(void);
void test_seat_all_untuned_edge_cases(void);

void test_c5mk_encode_commands(void);
void test_c5mk_decode_status_and_helpers(void);
void test_c5mk_decode_scan_and_ignore_sflink(void);
void test_c5mk_smoother_rejects_spike_and_tracks_step(void);
void test_c5mk_pass_detector_hysteresis_and_peak(void);

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_bands_shape);
    RUN_TEST(test_bands_raceband_exact);
    RUN_TEST(test_bands_lookup_roundtrip);
    RUN_TEST(test_bands_nearest_and_validation);
    RUN_TEST(test_bands_step_wraps);
    RUN_TEST(test_bands_step_from_off_raceband);
    RUN_TEST(test_bands_names);
    RUN_TEST(test_lap_first_crossing_is_not_a_lap);
    RUN_TEST(test_lap_second_crossing_records_delta);
    RUN_TEST(test_lap_bounce_below_minimum_is_ignored);
    RUN_TEST(test_lap_best_tracks_minimum);
    RUN_TEST(test_lap_not_armed_ignores_crossings);
    RUN_TEST(test_lap_out_of_order_crossing_is_ignored);
    RUN_TEST(test_lap_history_is_oldest_first);
    RUN_TEST(test_lap_history_wraps);
    RUN_TEST(test_lap_reset_clears_everything);
    RUN_TEST(test_lap_clamps_long_gap);
    RUN_TEST(test_calibration_typical_floor);
    RUN_TEST(test_calibration_quiet_floor);
    RUN_TEST(test_calibration_high_floor_warns);
    RUN_TEST(test_calibration_saturates_without_overflow);
    RUN_TEST(test_calibration_always_has_hysteresis);
    RUN_TEST(test_seat_level_one_means_untuned);
    RUN_TEST(test_seat_all_untuned);
    RUN_TEST(test_seat_all_untuned_edge_cases);
    RUN_TEST(test_c5mk_encode_commands);
    RUN_TEST(test_c5mk_decode_status_and_helpers);
    RUN_TEST(test_c5mk_decode_scan_and_ignore_sflink);
    RUN_TEST(test_c5mk_smoother_rejects_spike_and_tracks_step);
    RUN_TEST(test_c5mk_pass_detector_hysteresis_and_peak);
    return UNITY_END();
}
