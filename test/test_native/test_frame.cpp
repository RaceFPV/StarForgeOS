// Framing for the StarForge binary link (src/link/frame.h) - the layer every
// daughterboard frame goes through, and until now the one link header with no
// host test. A decoder that resynchronises wrongly costs a race, so the cases
// here are the ones that matter on the wire: junk before a frame, a truncated
// frame, a bad CRC followed by a good frame, and the length guard.
#include <unity.h>

#include <cstring>

#include "link/frame.h"

namespace {

uint8_t g_frame[sflink::MAX_FRAME];

}  // namespace

void test_frame_crc16_check_value(void) {
  // CRC-16/CCITT-FALSE check value: "123456789" -> 0x29B1.
  TEST_ASSERT_EQUAL_UINT16(0x29B1, sflink::crc16(reinterpret_cast<const uint8_t*>("123456789"), 9));
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, sflink::crc16(nullptr, 0));
}

void test_frame_encode_layout(void) {
  const uint8_t payload[3] = {0x11, 0x22, 0x33};
  const size_t n = sflink::encode(sflink::T_SET_FREQ, 0x7A, payload, 3, g_frame, sizeof(g_frame));
  TEST_ASSERT_EQUAL_UINT(sflink::HEADER_LEN + 3 + 2, n);
  TEST_ASSERT_EQUAL_UINT8(sflink::MAGIC0, g_frame[0]);
  TEST_ASSERT_EQUAL_UINT8(sflink::MAGIC1, g_frame[1]);
  TEST_ASSERT_EQUAL_UINT8(sflink::PROTO_VER, g_frame[2]);
  TEST_ASSERT_EQUAL_UINT8(sflink::T_SET_FREQ, g_frame[3]);
  TEST_ASSERT_EQUAL_UINT8(0x7A, g_frame[4]);
  TEST_ASSERT_EQUAL_UINT8(3, g_frame[5]);
  TEST_ASSERT_EQUAL_MEMORY(payload, g_frame + sflink::HEADER_LEN, 3);

  // CRC is little-endian over ver..payload.
  const uint16_t crc = sflink::crc16(g_frame + 2, sflink::HEADER_LEN - 2 + 3);
  TEST_ASSERT_EQUAL_UINT8(crc & 0xFF, g_frame[n - 2]);
  TEST_ASSERT_EQUAL_UINT8(crc >> 8, g_frame[n - 1]);

  // A zero-length payload is legal and encodes to 8 bytes.
  TEST_ASSERT_EQUAL_UINT(8, sflink::encode(sflink::T_HELLO, 1, nullptr, 0, g_frame, sizeof(g_frame)));
}

void test_frame_encode_refuses_bad_input(void) {
  uint8_t big[sflink::MAX_PAYLOAD + 1] = {0};
  TEST_ASSERT_EQUAL_UINT(0, sflink::encode(sflink::T_LEVELS, 0, big, sflink::MAX_PAYLOAD + 1, g_frame,
                                           sizeof(g_frame)));
  // Buffer one byte short of the frame.
  const uint8_t payload[2] = {1, 2};
  uint8_t tight[sflink::HEADER_LEN + 2 + 2 - 1];
  TEST_ASSERT_EQUAL_UINT(0, sflink::encode(sflink::T_LEVELS, 0, payload, 2, tight, sizeof(tight)));
  // Exactly the right size is accepted.
  uint8_t exact[sflink::HEADER_LEN + 2 + 2];
  TEST_ASSERT_EQUAL_UINT(sizeof(exact), sflink::encode(sflink::T_LEVELS, 0, payload, 2, exact, sizeof(exact)));
  // Non-zero length with a null payload is refused, not CRC'd from stack garbage.
  TEST_ASSERT_EQUAL_UINT(0, sflink::encode(sflink::T_LEVELS, 0, nullptr, 2, exact, sizeof(exact)));
}

void test_frame_decode_levels_rejects_impossible_count(void) {
  uint8_t levels[8] = {0};
  // count 128: 1 + 2*128 wraps a uint8_t to 1, so a 1-byte payload used to pass.
  const uint8_t wrap[1] = {128};
  TEST_ASSERT_EQUAL_INT(-1, sflink::decodeLevels(wrap, 1, levels));
  // more entries than the 8 seats the buffer holds
  uint8_t nine[1 + 9 * 2] = {9};
  TEST_ASSERT_EQUAL_INT(-1, sflink::decodeLevels(nine, sizeof nine, levels));
  // a payload shorter than its own count claims
  const uint8_t short3[3] = {3, 0, 100};
  TEST_ASSERT_EQUAL_INT(-1, sflink::decodeLevels(short3, sizeof short3, levels));
}

void test_frame_decoder_roundtrip_byte_at_a_time(void) {
  const uint8_t payload[4] = {0xA5, 0x5A, 0x00, 0xFF};  // payload containing the magic pair
  const size_t n = sflink::encode(sflink::T_PASS, 9, payload, 4, g_frame, sizeof(g_frame));
  TEST_ASSERT_TRUE(n > 0);

  sflink::Decoder dec;
  int hits = 0;
  for (size_t i = 0; i < n; ++i) {
    if (dec.push(g_frame[i])) {
      ++hits;
      TEST_ASSERT_EQUAL_UINT(i, n - 1);  // only completes on the last byte
      TEST_ASSERT_EQUAL_UINT8(sflink::T_PASS, dec.type());
      TEST_ASSERT_EQUAL_UINT8(9, dec.seq());
      TEST_ASSERT_EQUAL_UINT8(sflink::PROTO_VER, dec.ver());
      TEST_ASSERT_EQUAL_UINT8(4, dec.len());
      TEST_ASSERT_EQUAL_MEMORY(payload, dec.payload(), 4);
    }
  }
  TEST_ASSERT_EQUAL_INT(1, hits);
}

void test_frame_decoder_resyncs_after_junk(void) {
  const uint8_t payload[2] = {0x42, 0x43};
  const size_t n = sflink::encode(sflink::T_LEVELS, 3, payload, 2, g_frame, sizeof(g_frame));

  sflink::Decoder dec;
  // Junk, a stray A5, a frame that starts A5 A5 (second A5 is the real start),
  // then the frame itself. Nothing before the real frame may decode.
  const uint8_t junk[] = {0x00, 0xFF, 0xA5, 0x13, 0x5A, 0xA5, 0xA5};
  for (uint8_t b : junk) TEST_ASSERT_FALSE(dec.push(b));
  for (size_t i = 0; i < n; ++i) {
    const bool got = dec.push(g_frame[i]);
    if (i + 1 < n) TEST_ASSERT_FALSE(got);
    else {
      TEST_ASSERT_TRUE(got);
      TEST_ASSERT_EQUAL_UINT8(sflink::T_LEVELS, dec.type());
      TEST_ASSERT_EQUAL_UINT8(3, dec.seq());
      TEST_ASSERT_EQUAL_MEMORY(payload, dec.payload(), 2);
    }
  }
}

void test_frame_decoder_rejects_bad_crc_then_finds_next(void) {
  const uint8_t a[2] = {0x01, 0x02};
  const size_t na = sflink::encode(sflink::T_LEVELS, 1, a, 2, g_frame, sizeof(g_frame));
  uint8_t bad[sflink::MAX_FRAME];
  std::memcpy(bad, g_frame, na);
  bad[na - 1] ^= 0xFF;  // corrupt the CRC

  const size_t nb = sflink::encode(sflink::T_PASS, 2, a, 2, g_frame, sizeof(g_frame));

  sflink::Decoder dec;
  int hits = 0;
  for (size_t i = 0; i < na; ++i) {
    if (dec.push(bad[i])) ++hits;  // the bad frame must not decode
  }
  for (size_t i = 0; i < nb; ++i) {
    if (dec.push(g_frame[i])) {
      ++hits;
      TEST_ASSERT_EQUAL_UINT8(sflink::T_PASS, dec.type());
      TEST_ASSERT_EQUAL_UINT8(2, dec.seq());
    }
  }
  TEST_ASSERT_EQUAL_INT(1, hits);
}

void test_frame_decoder_rejects_impossible_length(void) {
  // Header claiming 90 bytes of payload (0x5A - the C5MK 'M' record length that
  // shares the A5 sync byte) must be dropped at the length byte, not waited on.
  uint8_t hdr[sflink::HEADER_LEN] = {sflink::MAGIC0, sflink::MAGIC1, sflink::PROTO_VER,
                                     sflink::T_LEVELS, 0, 0x5A};
  sflink::Decoder dec;
  for (size_t i = 0; i < sizeof(hdr); ++i) TEST_ASSERT_FALSE(dec.push(hdr[i]));

  // A valid frame right after it still decodes: the decoder did not wedge.
  const size_t n = sflink::encode(sflink::T_HELLO_ACK, 5, nullptr, 0, g_frame, sizeof(g_frame));
  int hits = 0;
  for (size_t i = 0; i < n; ++i) {
    if (dec.push(g_frame[i])) ++hits;
  }
  TEST_ASSERT_EQUAL_INT(1, hits);
  TEST_ASSERT_EQUAL_UINT8(sflink::T_HELLO_ACK, dec.type());
  TEST_ASSERT_EQUAL_UINT8(0, dec.len());
}

void test_frame_decoder_two_frames_back_to_back(void) {
  const uint8_t p1[1] = {7};
  const uint8_t p2[3] = {1, 2, 3};
  uint8_t wire[sflink::MAX_FRAME * 2];
  const size_t n1 = sflink::encode(sflink::T_LEVELS, 1, p1, 1, wire, sizeof(wire));
  const size_t n2 = sflink::encode(sflink::T_PASS, 2, p2, 3, wire + n1, sizeof(wire) - n1);

  sflink::Decoder dec;
  int hits = 0;
  for (size_t i = 0; i < n1 + n2; ++i) {
    if (dec.push(wire[i])) {
      ++hits;
      if (hits == 1) {
        TEST_ASSERT_EQUAL_UINT8(sflink::T_LEVELS, dec.type());
        TEST_ASSERT_EQUAL_UINT8(1, dec.len());
      } else {
        TEST_ASSERT_EQUAL_UINT8(sflink::T_PASS, dec.type());
        TEST_ASSERT_EQUAL_UINT8(3, dec.len());
        TEST_ASSERT_EQUAL_MEMORY(p2, dec.payload(), 3);
      }
    }
  }
  TEST_ASSERT_EQUAL_INT(2, hits);
}

// The receive task can stamp a frame between the main loop reading the clock and
// comparing it. Unsigned, that is a silence of 49 days and a lost daughterboard.
void test_silence_never_goes_negative(void) {
    TEST_ASSERT_EQUAL_UINT32(0, sflink::silentMs(1000, 1010));
    TEST_ASSERT_EQUAL_UINT32(0, sflink::silentMs(1000, 1000));
    TEST_ASSERT_EQUAL_UINT32(3001, sflink::silentMs(4001, 1000));
    TEST_ASSERT_EQUAL_UINT32(20, sflink::silentMs(10, 0xFFFFFFFFu - 9u));   // millis() wrap
}
