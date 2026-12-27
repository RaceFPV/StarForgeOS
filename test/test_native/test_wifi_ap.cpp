#include <string.h>

#include <unity.h>

#include "settings/wifi_ap.h"

// The AP rules that used to be inline in wifi_manager.cpp and never tested.

void test_wifi_ap_ssid_is_prefix_plus_mac(void) {
    char ssid[33];
    sf::formatApSsid("SFOS", 0x1A2B, ssid, sizeof ssid);
    TEST_ASSERT_EQUAL_STRING("SFOS-1A2B", ssid);
    sf::formatApSsid("SFOS", 0x0000, ssid, sizeof ssid);
    TEST_ASSERT_EQUAL_STRING("SFOS-0000", ssid);
    // Single digit bytes keep the leading zero (full two-byte hex).
    sf::formatApSsid("SFOS", 0x0A0B, ssid, sizeof ssid);
    TEST_ASSERT_EQUAL_STRING("SFOS-0A0B", ssid);
    // Truncates safely, never overflows.
    char tiny[6];
    sf::formatApSsid("STARFORGE", 0xABCD, tiny, sizeof tiny);
    TEST_ASSERT_EQUAL_STRING("STARF", tiny);
}

void test_wifi_ap_defaults_are_open(void) {
    const sf::ApSettings s = sf::buildApSettings("SFOS", 0x1A2B, "");
    TEST_ASSERT_EQUAL_STRING("SFOS-1A2B", s.ssid);
    TEST_ASSERT_EQUAL_STRING("", s.password);
    TEST_ASSERT_TRUE(s.open);
    TEST_ASSERT_EQUAL_UINT8(1, s.channel);
    TEST_ASSERT_EQUAL_UINT8(4, s.max_clients);

    const sf::ApSettings none = sf::buildApSettings("SFOS", 0x1A2B, nullptr);
    TEST_ASSERT_TRUE(none.open);
}

void test_wifi_ap_password_rules(void) {
    // 8..63 characters -> WPA2-PSK.
    const sf::ApSettings ok = sf::buildApSettings("SFOS", 0x0001, "racepass1");
    TEST_ASSERT_FALSE(ok.open);
    TEST_ASSERT_EQUAL_STRING("racepass1", ok.password);

    // 7 is too short for WPA2: ignored, the AP stays open.
    const sf::ApSettings too_short = sf::buildApSettings("SFOS", 0x0001, "1234567");
    TEST_ASSERT_TRUE(too_short.open);
    TEST_ASSERT_EQUAL_STRING("", too_short.password);

    // 8 is the minimum.
    TEST_ASSERT_FALSE(sf::buildApSettings("SFOS", 0x0001, "12345678").open);

    // 63 fits, 64 does not.
    char p63[64];
    memset(p63, 'a', 63);
    p63[63] = '\0';
    TEST_ASSERT_FALSE(sf::buildApSettings("SFOS", 0x0001, p63).open);

    char p64[65];
    memset(p64, 'a', 64);
    p64[64] = '\0';
    TEST_ASSERT_TRUE(sf::buildApSettings("SFOS", 0x0001, p64).open);
}
