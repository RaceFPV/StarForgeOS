// Receiver routing rules (src/link/receiver_policy.h).
//
// These are the rules the bench kept tripping over: a late daughterboard that
// answered after the probe window must be picked up while nothing has been
// timed, but a source must never change under a running race, and a link that
// drops after being chosen is reported lost - not silently replaced by the
// RX5808 that is not fitted.
#include <unity.h>

#include "link/receiver_policy.h"

namespace {

rx::Poll poll(uint8_t active, bool settled, bool connected, bool promote, uint32_t elapsed) {
  rx::Poll p;
  p.caps = rx::kCapSpi | rx::kCapC5;
  p.active = active;
  p.settled = settled;
  p.link_connected = connected;
  p.promote_allowed = promote;
  p.elapsed_ms = elapsed;
  return p;
}

}  // namespace

void test_receiver_boot_preferences_win(void) {
  // A saved preference is honoured whatever the board can do.
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcC5, rx::bootSource(rx::kPrefC5, rx::kCapSpi | rx::kCapC5));
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcC5, rx::bootSource(rx::kPrefC5, rx::kCapSpi));
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcSpi, rx::bootSource(rx::kPrefSpi, rx::kCapSpi | rx::kCapC5));
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcSpi, rx::bootSource(rx::kPrefSpi, rx::kCapC5));
}

void test_receiver_boot_auto_probes_only_when_it_can(void) {
  TEST_ASSERT_EQUAL_UINT8(rx::kProbe, rx::bootSource(rx::kPrefAuto, rx::kCapSpi | rx::kCapC5));
  // No C5 capability: nothing to probe, infer from the pins.
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcSpi, rx::bootSource(rx::kPrefAuto, rx::kCapSpi));
  // Neither capability: nothing to use, say so instead of pretending.
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcNone, rx::bootSource(rx::kPrefAuto, 0));
}

void test_receiver_poll_waits_out_the_window(void) {
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcNone, false, false, true, 0)));
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcNone, false, true, true, 1499)));
  // The window closes: an answer wins over the pin inference.
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcC5, rx::pollSettle(poll(rx::kSrcNone, false, true, true, 1500)));
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcSpi, rx::pollSettle(poll(rx::kSrcNone, false, false, true, 1500)));
}

void test_receiver_poll_falls_back_to_spi_not_to_nothing(void) {
  rx::Poll p = poll(rx::kSrcNone, false, false, true, 2000);
  p.caps = rx::kCapC5;  // daughterboard board, no SPI path at all
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcNone, rx::pollSettle(p));
}

void test_receiver_poll_promotes_late_answer_only_when_allowed(void) {
  // SPI fallback taken, daughterboard answers later, nothing timed yet.
  TEST_ASSERT_EQUAL_UINT8(rx::kSrcC5, rx::pollSettle(poll(rx::kSrcSpi, true, true, true, 5000)));
  // Same, but a race is armed or a lap exists: never mid-session.
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcSpi, true, true, false, 5000)));
  // Still nothing answering: stay on the fallback.
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcSpi, true, false, true, 5000)));
}

void test_receiver_poll_never_leaves_a_settled_link(void) {
  // A chosen link that stops answering is reported lost by ReceiverRouter::lost();
  // the router does not re-decide, or a brown-out would look like a working timer.
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcC5, true, false, true, 99999)));
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcC5, true, true, true, 99999)));
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcNone, true, true, true, 99999)));
  // A settled SPI board with no daughterboard answering never promotes.
  TEST_ASSERT_EQUAL_UINT8(rx::kStay, rx::pollSettle(poll(rx::kSrcSpi, true, false, true, 99999)));
}
