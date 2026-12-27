#include <unity.h>

#include <cstring>

#include "link/c5mk_proto.h"

namespace {

size_t buildWireScan(uint8_t seq, uint32_t t0, uint8_t mask,
                     const uint16_t vals[8], const uint16_t dts[8],
                     uint8_t* out) {
  const uint8_t slots = c5mk::popcount8(mask);
  const uint8_t len = static_cast<uint8_t>(7u + 4u * slots);
  out[0] = c5mk::kSync;
  out[1] = len;
  out[2] = c5mk::kTypeMulti;
  out[3] = seq;
  out[4] = static_cast<uint8_t>(t0 & 0xFFu);
  out[5] = static_cast<uint8_t>((t0 >> 8) & 0xFFu);
  out[6] = static_cast<uint8_t>((t0 >> 16) & 0xFFu);
  out[7] = static_cast<uint8_t>((t0 >> 24) & 0xFFu);
  out[8] = mask;
  size_t pos = 9;
  for (uint8_t i = 0; i < 8; ++i) {
    if (!(mask & (1u << i))) continue;
    out[pos++] = static_cast<uint8_t>(vals[i] & 0xFFu);
    out[pos++] = static_cast<uint8_t>((vals[i] >> 8) & 0xFFu);
    out[pos++] = static_cast<uint8_t>(dts[i] & 0xFFu);
    out[pos++] = static_cast<uint8_t>((dts[i] >> 8) & 0xFFu);
  }
  out[pos] = c5mk::crc8(out + 1, static_cast<size_t>(len) + 1u);
  return pos + 1u;
}

}  // namespace

void test_c5mk_encode_commands(void) {
  char buf[96];
  size_t n = c5mk::encodeQuery(buf, sizeof(buf), false);
  TEST_ASSERT_EQUAL_UINT(5, n);
  TEST_ASSERT_EQUAL_STRING("Q*51\n", buf);

  n = c5mk::encodeQuery(buf, sizeof(buf), true);
  TEST_ASSERT_EQUAL_UINT(6, n);
  TEST_ASSERT_EQUAL_STRING("\nQ*51\n", buf);

  n = c5mk::encodeGain(30, buf, sizeof(buf));
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_UINT8('*', buf[n - 4]);
  TEST_ASSERT_EQUAL_UINT8('\n', buf[n - 1]);

  const uint16_t raceband[8] = {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917};
  n = c5mk::encodeScanList(raceband, 8, buf, sizeof(buf));
  TEST_ASSERT_TRUE(n > 40);
  TEST_ASSERT_EQUAL_INT(0, std::strncmp(buf, "P,5658,5695,5732,5769,5806,5843,5880,5917*", 42));
}

void test_c5mk_decode_status_and_helpers(void) {
  char line[112];
  size_t n = c5mk::encodeLine("S,0,30,SCAN,3,1.3.0,xiaoc5", line, sizeof(line));
  TEST_ASSERT_TRUE(n > 0);

  c5mk::Decoder dec;
  c5mk::Decoder::Event ev = c5mk::Decoder::Event::None;
  for (size_t i = 0; i < n; ++i) {
    ev = dec.feed(static_cast<uint8_t>(line[i]));
  }
  TEST_ASSERT_EQUAL_INT(static_cast<int>(c5mk::Decoder::Event::Status), static_cast<int>(ev));
  TEST_ASSERT_EQUAL_UINT16(0, dec.status().freq);
  TEST_ASSERT_EQUAL_INT16(30, dec.status().gain);
  TEST_ASSERT_EQUAL_STRING("SCAN", dec.status().state);
  TEST_ASSERT_EQUAL_UINT8(3, dec.status().firmware);
  TEST_ASSERT_EQUAL_STRING("1.3.0", dec.status().version);
  TEST_ASSERT_EQUAL_STRING("xiaoc5", dec.status().board);

  uint8_t maj = 0, min = 0, pat = 0;
  c5mk::parseSemver(dec.status().version, &maj, &min, &pat);
  TEST_ASSERT_EQUAL_UINT8(1, maj);
  TEST_ASSERT_EQUAL_UINT8(3, min);
  TEST_ASSERT_EQUAL_UINT8(0, pat);

  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_STANDARD, c5mk::inferLinkPair("c5mkaio"));
  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_LEGACY, c5mk::inferLinkPair("xiaoc5"));
  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_OTHER, c5mk::inferLinkPair("c5zero"));
  // starforge-legacy >= 2.3.0 board names
  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_LEGACY, c5mk::inferLinkPair("sf-xiaoc5"));
  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_OTHER, c5mk::inferLinkPair("sf-c5zero"));
  TEST_ASSERT_EQUAL_UINT8(sflink::LINK_PAIR_OTHER, c5mk::inferLinkPair("sf-c5"));
  TEST_ASSERT_TRUE(c5mk::isStarForgeBoard("sf-xiaoc5"));
  TEST_ASSERT_FALSE(c5mk::isStarForgeBoard("xiaoc5"));

  // Corrupted checksum is dropped.
  line[n - 2] = (line[n - 2] == '0') ? '1' : '0';
  ev = c5mk::Decoder::Event::None;
  for (size_t i = 0; i < n; ++i) {
    ev = dec.feed(static_cast<uint8_t>(line[i]));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(c5mk::Decoder::Event::None), static_cast<int>(ev));
  }
}

void test_c5mk_decode_scan_and_ignore_sflink(void) {
  c5mk::Decoder dec;

  // StarForge binary HELLO_ACK frame (0xA5 0x5A ...) must be rejected at byte 2
  // (0x5A = 90 > 39) without wedging the decoder.
  uint8_t sf_frame[sflink::MAX_FRAME];
  const uint8_t payload[9] = {1, 2, 2, 1, 8, 8, 0x1C, 0, 1};
  const size_t sfn = sflink::encode(sflink::T_HELLO_ACK, 0, payload, sizeof(payload),
                                    sf_frame, sizeof(sf_frame));
  TEST_ASSERT_TRUE(sfn > 0);
  for (size_t i = 0; i < sfn; ++i) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(c5mk::Decoder::Event::None),
                          static_cast<int>(dec.feed(sf_frame[i])));
  }

  // Immediately followed by a valid 3-slot C5MK binary 'M' scan record.
  const uint8_t mask = (1u << 0) | (1u << 2) | (1u << 7);
  const uint16_t vals[8] = {120, 0, 740, 0, 0, 0, 0, c5mk::kSampleFailedBit};
  const uint16_t dts[8] = {0, 0, 260, 0, 0, 0, 0, 910};
  uint8_t wire[64];
  const size_t wn = buildWireScan(17, 5000000u, mask, vals, dts, wire);
  TEST_ASSERT_EQUAL_UINT(22, wn);

  c5mk::Decoder::Event ev = c5mk::Decoder::Event::None;
  for (size_t i = 0; i < wn; ++i) {
    ev = dec.feed(wire[i]);
  }
  TEST_ASSERT_EQUAL_INT(static_cast<int>(c5mk::Decoder::Event::Scan), static_cast<int>(ev));
  TEST_ASSERT_EQUAL_UINT8(17, dec.scan().seq);
  TEST_ASSERT_EQUAL_UINT32(5000000u, dec.scan().t0_us);
  TEST_ASSERT_EQUAL_UINT8(mask, dec.scan().mask);
  TEST_ASSERT_EQUAL_UINT16(120, dec.scan().value[0]);
  TEST_ASSERT_EQUAL_UINT16(740, dec.scan().value[2]);
  TEST_ASSERT_EQUAL_UINT16(260, dec.scan().dt_us[2]);
  TEST_ASSERT_TRUE((dec.scan().value[7] & c5mk::kSampleFailedBit) != 0);

  // Corrupted CRC-8 must be rejected.
  wire[wn - 1] ^= 0xFFu;
  for (size_t i = 0; i < wn; ++i) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(c5mk::Decoder::Event::None),
                          static_cast<int>(dec.feed(wire[i])));
  }
}

void test_c5mk_smoother_rejects_spike_and_tracks_step(void) {
  c5mk::SeatSmoother sm;
  sm.reset();

  // Feed 100 ms of idle noise at 120 (10-bit -> 30 on 8-bit) at 1 kHz.
  uint32_t t = 1000;
  uint8_t out = 0;
  for (int i = 0; i < 100; ++i, t += 1000) {
    out = sm.push(120, t);
  }
  TEST_ASSERT_EQUAL_UINT8(30, out);

  // Inject a single huge spike (900) and immediately return to 120: the median
  // must stay at 30.
  out = sm.push(900, t); t += 1000;
  out = sm.push(120, t); t += 1000;
  out = sm.push(120, t); t += 1000;
  TEST_ASSERT_EQUAL_UINT8(30, out);

  // Sustained carrier at 720 (10-bit -> 180 on 8-bit) for 120 ms climbs cleanly.
  for (int i = 0; i < 120; ++i, t += 1000) {
    out = sm.push(720, t);
  }
  TEST_ASSERT_EQUAL_UINT8(180, out);
}

void test_c5mk_pass_detector_hysteresis_and_peak(void) {
  c5mk::SeatPassDetector det;
  det.setThresholds(100, 60);
  det.reset(true);  // 250 ms post-retune settle guard

  c5mk::SeatPassDetector::Pass pass;
  // Signal during settle window must not fire a pass.
  for (uint32_t t = 0; t < 240000; t += 10000) {
    TEST_ASSERT_FALSE(det.update(200, t, &pass));
  }
  // Drop back to idle past settle window.
  for (uint32_t t = 250000; t < 350000; t += 10000) {
    TEST_ASSERT_FALSE(det.update(30, t, &pass));
  }

  // Real gate crossing: rise through 100, plateau at 190 from 450..490 ms,
  // brief 20 ms multipath dip below 60 (must merge, not close), then exit for
  // >= 50 ms.
  TEST_ASSERT_FALSE(det.update(110, 400000, &pass));
  TEST_ASSERT_FALSE(det.update(190, 450000, &pass));
  TEST_ASSERT_FALSE(det.update(190, 490000, &pass));
  TEST_ASSERT_FALSE(det.update(50,  510000, &pass));  // start dip
  TEST_ASSERT_FALSE(det.update(50,  530000, &pass));  // only 20 ms < 50 ms
  TEST_ASSERT_FALSE(det.update(120, 540000, &pass));  // recovered -> same pass
  TEST_ASSERT_FALSE(det.update(40,  600000, &pass));  // final exit begins
  TEST_ASSERT_FALSE(det.update(40,  640000, &pass));  // 40 ms < 50 ms
  TEST_ASSERT_TRUE(det.update(40,   650000, &pass));  // 50 ms -> pass closes!

  TEST_ASSERT_EQUAL_UINT8(190, pass.peak);
  TEST_ASSERT_EQUAL_UINT32(470000u, pass.peak_us);    // midpoint of 450..490 ms
}

void test_c5mk_smoother_clock_reset_is_handled(void) {
  c5mk::SeatSmoother sm;
  // A live window: 1000 >> 2 = 250.
  TEST_ASSERT_EQUAL_UINT8(250, sm.push(1000, 1000000));
  // Inside the 3 ms step the level holds.
  TEST_ASSERT_EQUAL_UINT8(250, sm.push(100, 1000400));
  // The daughterboard reboots: its clock restarts near zero. That has to open a
  // fresh window instead of freezing the smoother for good.
  TEST_ASSERT_EQUAL_UINT8(25, sm.push(100, 50000));
}
