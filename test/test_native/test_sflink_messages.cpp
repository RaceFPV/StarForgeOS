// sflink message payloads (src/link/frame.h) - the byte layout of the wire
// protocol in docs/DAUGHTERBOARD_PROTOCOL.md. These are the offsets sf_link.cpp
// used to spell out by hand; the test round-trips each message through
// encode() + Decoder so a change on one side cannot pass unnoticed.
#include <unity.h>

#include <cstring>

#include "link/frame.h"

namespace {

uint8_t g_frame[sflink::MAX_FRAME];

}  // namespace

void test_sflink_set_seats_is_big_endian(void) {
  const uint16_t mhz[3] = {5658, 5917, 5800};
  uint8_t p[17];
  const uint8_t n = sflink::setSeatsPayload(p, sizeof(p), mhz, 3);
  TEST_ASSERT_EQUAL_UINT8(7, n);
  TEST_ASSERT_EQUAL_UINT8(3, p[0]);
  // 5658 = 0x161A, 5917 = 0x171D, 5800 = 0x16A8
  TEST_ASSERT_EQUAL_UINT8(0x16, p[1]);
  TEST_ASSERT_EQUAL_UINT8(0x1A, p[2]);
  TEST_ASSERT_EQUAL_UINT8(0x17, p[3]);
  TEST_ASSERT_EQUAL_UINT8(0x1D, p[4]);
  TEST_ASSERT_EQUAL_UINT8(0x16, p[5]);
  TEST_ASSERT_EQUAL_UINT8(0xA8, p[6]);

  // Eight seats is the maximum; 0 and 9 are refused.
  uint16_t eight[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  TEST_ASSERT_EQUAL_UINT8(17, sflink::setSeatsPayload(p, sizeof(p), eight, 8));
  TEST_ASSERT_EQUAL_UINT8(0, sflink::setSeatsPayload(p, sizeof(p), eight, 0));
  TEST_ASSERT_EQUAL_UINT8(0, sflink::setSeatsPayload(p, sizeof(p), eight, 9));
  // A payload buffer one byte short is refused, not overrun.
  TEST_ASSERT_EQUAL_UINT8(0, sflink::setSeatsPayload(p, 6, mhz, 3));
}

void test_sflink_set_freq_and_thresholds_payloads(void) {
  uint8_t p[4];
  TEST_ASSERT_EQUAL_UINT8(3, sflink::setFreqPayload(p, sizeof(p), 2, 5800));
  TEST_ASSERT_EQUAL_UINT8(2, p[0]);
  TEST_ASSERT_EQUAL_UINT8(0x16, p[1]);
  TEST_ASSERT_EQUAL_UINT8(0xA8, p[2]);
  TEST_ASSERT_EQUAL_UINT8(0, sflink::setFreqPayload(p, 2, 2, 5800));

  TEST_ASSERT_EQUAL_UINT8(3, sflink::setThresholdsPayload(p, sizeof(p), 5, 128, 122));
  TEST_ASSERT_EQUAL_UINT8(5, p[0]);
  TEST_ASSERT_EQUAL_UINT8(128, p[1]);
  TEST_ASSERT_EQUAL_UINT8(122, p[2]);
}

void test_sflink_time_sync_is_little_endian(void) {
  uint8_t p[4];
  TEST_ASSERT_EQUAL_UINT8(4, sflink::timeSyncPayload(p, sizeof(p), 0x12345678u));
  TEST_ASSERT_EQUAL_UINT8(0x78, p[0]);
  TEST_ASSERT_EQUAL_UINT8(0x56, p[1]);
  TEST_ASSERT_EQUAL_UINT8(0x34, p[2]);
  TEST_ASSERT_EQUAL_UINT8(0x12, p[3]);
  TEST_ASSERT_EQUAL_UINT8(0, sflink::timeSyncPayload(p, 3, 1));
  TEST_ASSERT_EQUAL_UINT32(0x12345678u, sflink::readU32Le(p));
}

void test_sflink_hello_ack_decode(void) {
  // proto 1, fw 2.3.0, 8/8 seats, caps 0x001C, link 1
  const uint8_t p[9] = {1, 2, 3, 0, 8, 8, 0x1C, 0x00, 1};
  sflink::HelloAck a;
  TEST_ASSERT_TRUE(sflink::decodeHelloAck(p, sizeof(p), &a));
  TEST_ASSERT_EQUAL_UINT8(1, a.proto);
  TEST_ASSERT_EQUAL_UINT8(2, a.fw_major);
  TEST_ASSERT_EQUAL_UINT8(3, a.fw_minor);
  TEST_ASSERT_EQUAL_UINT8(0, a.fw_patch);
  TEST_ASSERT_EQUAL_UINT8(8, a.seats_max);
  TEST_ASSERT_EQUAL_UINT8(8, a.seats_active);
  TEST_ASSERT_EQUAL_UINT16(0x001C, a.caps);
  TEST_ASSERT_EQUAL_UINT8(1, a.link);

  TEST_ASSERT_FALSE(sflink::decodeHelloAck(p, 8, &a));  // one byte short
  sflink::HelloAck b;
  // Big-endian caps would decode as 0x1C00 here; pin that the pair is LE.
  const uint8_t swapped[9] = {1, 2, 3, 0, 8, 8, 0x00, 0x1C, 1};
  TEST_ASSERT_TRUE(sflink::decodeHelloAck(swapped, sizeof(swapped), &b));
  TEST_ASSERT_EQUAL_UINT16(0x1C00, b.caps);
}

void test_sflink_pass_decode_uses_node_clock(void) {
  // seat 3, flags 0, enter_us = 0x01020304, exit_us = 5, peak 210
  uint8_t p[11] = {3, 0, 0x04, 0x03, 0x02, 0x01, 5, 0, 0, 0, 210};
  sflink::Pass pass;
  TEST_ASSERT_TRUE(sflink::decodePass(p, sizeof(p), &pass));
  TEST_ASSERT_EQUAL_UINT8(3, pass.seat);
  TEST_ASSERT_EQUAL_UINT8(0, pass.flags);
  TEST_ASSERT_EQUAL_UINT32(0x01020304u, pass.enter_us);
  TEST_ASSERT_EQUAL_UINT32(5u, pass.exit_us);
  TEST_ASSERT_EQUAL_UINT8(210, pass.peak);

  TEST_ASSERT_FALSE(sflink::decodePass(p, 10, &pass));  // short
  p[0] = 8;                                              // seat out of range
  TEST_ASSERT_FALSE(sflink::decodePass(p, sizeof(p), &pass));
}

void test_sflink_levels_decode(void) {
  const uint8_t p[7] = {3, 0, 100, 2, 150, 7, 255};
  uint8_t levels[8] = {9, 9, 9, 9, 9, 9, 9, 9};
  TEST_ASSERT_EQUAL_INT(3, sflink::decodeLevels(p, sizeof(p), levels));
  TEST_ASSERT_EQUAL_UINT8(100, levels[0]);
  TEST_ASSERT_EQUAL_UINT8(150, levels[2]);
  TEST_ASSERT_EQUAL_UINT8(255, levels[7]);
  TEST_ASSERT_EQUAL_UINT8(9, levels[1]);  // untouched

  TEST_ASSERT_EQUAL_INT(-1, sflink::decodeLevels(p, 5, levels));  // claims 3, has 5 bytes
  const uint8_t empty[1] = {0};
  TEST_ASSERT_EQUAL_INT(0, sflink::decodeLevels(empty, 1, levels));  // valid, no entries
  const uint8_t bad_seat[3] = {1, 9, 100};
  TEST_ASSERT_EQUAL_INT(0, sflink::decodeLevels(bad_seat, 3, levels));  // seat 9 is skipped
}

// The whole path: build a payload, frame it, feed the bytes to the Decoder,
// and decode the payload the Decoder hands back.
void test_sflink_messages_round_trip_through_the_framing(void) {
  const uint16_t mhz[8] = {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917};
  uint8_t payload[sflink::MAX_PAYLOAD];
  const uint8_t plen = sflink::setSeatsPayload(payload, sizeof(payload), mhz, 8);
  TEST_ASSERT_EQUAL_UINT8(17, plen);
  const size_t n = sflink::encode(sflink::T_SET_SEATS, 42, payload, plen, g_frame, sizeof(g_frame));
  TEST_ASSERT_TRUE(n > 0);

  sflink::Decoder dec;
  int hits = 0;
  for (size_t i = 0; i < n; ++i) {
    if (dec.push(g_frame[i])) ++hits;
  }
  TEST_ASSERT_EQUAL_INT(1, hits);
  TEST_ASSERT_EQUAL_UINT8(sflink::T_SET_SEATS, dec.type());
  TEST_ASSERT_EQUAL_UINT8(42, dec.seq());
  TEST_ASSERT_EQUAL_UINT8(plen, dec.len());
  TEST_ASSERT_EQUAL_UINT8(8, dec.payload()[0]);
  TEST_ASSERT_EQUAL_UINT8(0x16, dec.payload()[1]);
  TEST_ASSERT_EQUAL_UINT8(0x1A, dec.payload()[2]);
  TEST_ASSERT_EQUAL_UINT8(0x17, dec.payload()[15]);
  TEST_ASSERT_EQUAL_UINT8(0x1D, dec.payload()[16]);

  // Same for a PASS coming the other way.
  uint8_t pass[11] = {7, 1, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 222};
  const size_t pn = sflink::encode(sflink::T_PASS, 1, pass, sizeof(pass), g_frame, sizeof(g_frame));
  sflink::Decoder rx;
  for (size_t i = 0; i < pn; ++i) rx.push(g_frame[i]);
  sflink::Pass decoded;
  TEST_ASSERT_EQUAL_UINT8(sflink::T_PASS, rx.type());
  TEST_ASSERT_TRUE(sflink::decodePass(rx.payload(), rx.len(), &decoded));
  TEST_ASSERT_EQUAL_UINT8(7, decoded.seat);
  TEST_ASSERT_EQUAL_UINT8(1, decoded.flags);
  TEST_ASSERT_EQUAL_UINT32(0x12345678u, decoded.enter_us);
  TEST_ASSERT_EQUAL_UINT8(222, decoded.peak);
}
