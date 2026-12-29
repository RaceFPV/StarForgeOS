// PlatformIO's unity runner does not synthesise a main() on the native
// platform, so the suite provides one. Add each new test file's cases here -
// a test that is not in RUN_TEST silently never runs.
#include <unity.h>

// bands
void test_bands_shape(void);
void test_bands_raceband_exact(void);
void test_bands_lookup_roundtrip(void);
void test_bands_nearest_and_validation(void);
void test_bands_step_wraps(void);
void test_bands_step_from_off_raceband(void);
void test_bands_names(void);
void test_bands_hd_band(void);

// wifi ap settings
void test_wifi_ap_ssid_is_prefix_plus_mac(void);
void test_wifi_ap_defaults_are_open(void);
void test_wifi_ap_password_rules(void);

// board pin maps (one TU per board)
void test_board_pins_esp32_s3_touch(void);
void test_board_pins_jc2432w328c(void);
void test_board_pins_esp32_s3_devkit(void);
void test_board_pins_esp32_s3_t_energy(void);
void test_board_pins_esp32dev(void);
void test_board_pins_esp32_c6(void);
void test_board_pins_esp32_c3(void);

// lap timer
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
void test_lap_peak_is_recorded_with_the_lap(void);
void test_lap_survives_the_node_clock_wrap(void);
void test_lap_history_window(void);
void test_export_streams_through_a_small_buffer(void);
void test_export_stream_failure_is_reported(void);
void test_silence_never_goes_negative(void);

// calibration
void test_calibration_typical_floor(void);
void test_calibration_quiet_floor(void);
void test_calibration_high_floor_warns(void);
void test_calibration_saturates_without_overflow(void);
void test_calibration_always_has_hysteresis(void);

// seat health
void test_seat_level_one_means_untuned(void);
void test_seat_all_untuned(void);
void test_seat_all_untuned_edge_cases(void);

// C5MK protocol
void test_c5mk_encode_commands(void);
void test_c5mk_decode_status_and_helpers(void);
void test_c5mk_decode_scan_and_ignore_sflink(void);
void test_c5mk_smoother_rejects_spike_and_tracks_step(void);
void test_c5mk_pass_detector_hysteresis_and_peak(void);

// bounded JSON writer
void test_writer_appends_and_reports_size(void);
void test_writer_exact_fit(void);
void test_writer_refuses_overflow_and_keeps_buffer_intact(void);
void test_writer_is_sticky_after_failure(void);
void test_writer_escapes_strings(void);
void test_writer_string_rolls_back_when_it_does_not_fit(void);
void test_writer_fmt_truncation_is_rejected(void);
void test_writer_key_value_helpers(void);

// web control API
void test_web_api_params(void);
void test_web_api_registry_is_consistent(void);
void test_web_api_race_control(void);
void test_web_api_unknown_path_and_wrong_verb(void);
void test_web_api_set_frequency(void);
void test_web_api_set_seat_frequency(void);
void test_web_api_set_threshold(void);
void test_web_api_set_seat_threshold(void);
void test_web_api_calibrate(void);
void test_web_api_select_seat(void);
void test_web_api_audio_and_view(void);
void test_web_api_pilots(void);
void test_web_api_set_countdown(void);
void test_web_api_every_post_action_is_dispatched(void);
void test_web_api_get_paths(void);

// web response formatters
void test_status_minimal_shape(void);
void test_status_full_fits_two_kilobytes(void);
void test_status_refuses_rather_than_truncates(void);
void test_status_caps_seat_detail_at_eight(void);
void test_status_seat_threshold_fields(void);
void test_status_c5_proto_names(void);
void test_laps_rows_and_json(void);
void test_seat_laps_fits_its_buffer(void);
void test_channels_come_from_the_band_table(void);
void test_rssi_history_json(void);

// race export
void test_export_json_shape(void);
void test_export_csv_shape(void);
void test_export_empty_is_still_valid(void);
void test_export_full_size_fits(void);
void test_export_refuses_small_buffer(void);

// page <-> API contract
void test_web_contract_files_present(void);
void test_web_contract_every_handler_has_an_action(void);
void test_web_contract_paths_match_both_ways(void);
void test_web_contract_post_actions_have_unique_routes(void);
void test_web_contract_cache_bust_matches(void);
void test_web_contract_global_wrappers_exist(void);
void test_web_contract_boot_prompt_matches_welcome(void);

// sflink framing
void test_frame_crc16_check_value(void);
void test_frame_encode_layout(void);
void test_frame_encode_refuses_bad_input(void);
void test_frame_decode_levels_rejects_impossible_count(void);
void test_lap_rebase_lets_a_rebooted_node_clock_count_again(void);
void test_c5mk_smoother_clock_reset_is_handled(void);
void test_web_json_isbandname_accepts_hd(void);
void test_frame_decoder_roundtrip_byte_at_a_time(void);
void test_frame_decoder_resyncs_after_junk(void);
void test_frame_decoder_rejects_bad_crc_then_finds_next(void);
void test_frame_decoder_rejects_impossible_length(void);
void test_frame_decoder_two_frames_back_to_back(void);

// sflink message payloads
void test_sflink_set_seats_is_big_endian(void);
void test_sflink_set_freq_and_thresholds_payloads(void);
void test_sflink_time_sync_is_little_endian(void);
void test_sflink_hello_ack_decode(void);
void test_sflink_pass_decode_uses_node_clock(void);
void test_sflink_levels_decode(void);
void test_sflink_messages_round_trip_through_the_framing(void);

// stored settings rules
void test_settings_stored_pair_passes_through(void);
void test_settings_legacy_threshold_migrates(void);
void test_settings_missing_halves_fall_back_to_defaults(void);
void test_settings_legacy_byte_still_written(void);
void test_settings_single_threshold_derives_exit(void);

// battery maths
void test_battery_adc_maps_with_the_divider(void);
void test_battery_offset_is_applied_and_clamped(void);
void test_battery_percentage_is_linear_and_clamped(void);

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
    RUN_TEST(test_bands_hd_band);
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
    RUN_TEST(test_lap_peak_is_recorded_with_the_lap);
    RUN_TEST(test_lap_survives_the_node_clock_wrap);
    RUN_TEST(test_lap_history_window);
    RUN_TEST(test_export_streams_through_a_small_buffer);
    RUN_TEST(test_export_stream_failure_is_reported);
    RUN_TEST(test_silence_never_goes_negative);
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
    RUN_TEST(test_writer_appends_and_reports_size);
    RUN_TEST(test_writer_exact_fit);
    RUN_TEST(test_writer_refuses_overflow_and_keeps_buffer_intact);
    RUN_TEST(test_writer_is_sticky_after_failure);
    RUN_TEST(test_writer_escapes_strings);
    RUN_TEST(test_writer_string_rolls_back_when_it_does_not_fit);
    RUN_TEST(test_writer_fmt_truncation_is_rejected);
    RUN_TEST(test_writer_key_value_helpers);
    RUN_TEST(test_web_api_params);
    RUN_TEST(test_web_api_registry_is_consistent);
    RUN_TEST(test_web_api_race_control);
    RUN_TEST(test_web_api_unknown_path_and_wrong_verb);
    RUN_TEST(test_web_api_set_frequency);
    RUN_TEST(test_web_api_set_seat_frequency);
    RUN_TEST(test_web_api_set_threshold);
    RUN_TEST(test_web_api_set_seat_threshold);
    RUN_TEST(test_web_api_calibrate);
    RUN_TEST(test_web_api_select_seat);
    RUN_TEST(test_web_api_audio_and_view);
    RUN_TEST(test_web_api_pilots);
    RUN_TEST(test_web_api_set_countdown);
    RUN_TEST(test_web_api_every_post_action_is_dispatched);
    RUN_TEST(test_web_api_get_paths);
    RUN_TEST(test_status_minimal_shape);
    RUN_TEST(test_status_full_fits_two_kilobytes);
    RUN_TEST(test_status_refuses_rather_than_truncates);
    RUN_TEST(test_status_caps_seat_detail_at_eight);
    RUN_TEST(test_status_seat_threshold_fields);
    RUN_TEST(test_status_c5_proto_names);
    RUN_TEST(test_laps_rows_and_json);
    RUN_TEST(test_seat_laps_fits_its_buffer);
    RUN_TEST(test_channels_come_from_the_band_table);
    RUN_TEST(test_rssi_history_json);
    RUN_TEST(test_export_json_shape);
    RUN_TEST(test_export_csv_shape);
    RUN_TEST(test_export_empty_is_still_valid);
    RUN_TEST(test_export_full_size_fits);
    RUN_TEST(test_export_refuses_small_buffer);
    RUN_TEST(test_web_contract_files_present);
    RUN_TEST(test_web_contract_every_handler_has_an_action);
    RUN_TEST(test_web_contract_paths_match_both_ways);
    RUN_TEST(test_web_contract_post_actions_have_unique_routes);
    RUN_TEST(test_web_contract_cache_bust_matches);
    RUN_TEST(test_web_contract_global_wrappers_exist);
    RUN_TEST(test_web_contract_boot_prompt_matches_welcome);
    RUN_TEST(test_frame_crc16_check_value);
    RUN_TEST(test_frame_encode_layout);
    RUN_TEST(test_frame_encode_refuses_bad_input);
    RUN_TEST(test_frame_decode_levels_rejects_impossible_count);
    RUN_TEST(test_lap_rebase_lets_a_rebooted_node_clock_count_again);
    RUN_TEST(test_c5mk_smoother_clock_reset_is_handled);
    RUN_TEST(test_web_json_isbandname_accepts_hd);
    RUN_TEST(test_frame_decoder_roundtrip_byte_at_a_time);
    RUN_TEST(test_frame_decoder_resyncs_after_junk);
    RUN_TEST(test_frame_decoder_rejects_bad_crc_then_finds_next);
    RUN_TEST(test_frame_decoder_rejects_impossible_length);
    RUN_TEST(test_frame_decoder_two_frames_back_to_back);
    RUN_TEST(test_sflink_set_seats_is_big_endian);
    RUN_TEST(test_sflink_set_freq_and_thresholds_payloads);
    RUN_TEST(test_sflink_time_sync_is_little_endian);
    RUN_TEST(test_sflink_hello_ack_decode);
    RUN_TEST(test_sflink_pass_decode_uses_node_clock);
    RUN_TEST(test_sflink_levels_decode);
    RUN_TEST(test_sflink_messages_round_trip_through_the_framing);
    RUN_TEST(test_settings_stored_pair_passes_through);
    RUN_TEST(test_settings_legacy_threshold_migrates);
    RUN_TEST(test_settings_missing_halves_fall_back_to_defaults);
    RUN_TEST(test_settings_legacy_byte_still_written);
    RUN_TEST(test_settings_single_threshold_derives_exit);
    RUN_TEST(test_battery_adc_maps_with_the_divider);
    RUN_TEST(test_battery_offset_is_applied_and_clamped);
    RUN_TEST(test_battery_percentage_is_linear_and_clamped);
    RUN_TEST(test_board_pins_esp32_s3_touch);
    RUN_TEST(test_board_pins_jc2432w328c);
    RUN_TEST(test_board_pins_esp32_s3_devkit);
    RUN_TEST(test_board_pins_esp32_s3_t_energy);
    RUN_TEST(test_board_pins_esp32dev);
    RUN_TEST(test_board_pins_esp32_c6);
    RUN_TEST(test_board_pins_esp32_c3);
    RUN_TEST(test_wifi_ap_ssid_is_prefix_plus_mac);
    RUN_TEST(test_wifi_ap_defaults_are_open);
    RUN_TEST(test_wifi_ap_password_rules);
    return UNITY_END();
}
