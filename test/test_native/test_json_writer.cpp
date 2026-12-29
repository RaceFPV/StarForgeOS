#include <unity.h>

#include <cstring>

#include "web/json_writer.h"

namespace {

size_t usedBytes(const char* buf, size_t cap) {
  // Everything up to the terminator, scanning the whole buffer so a missing
  // terminator is caught by the caller comparing sizes.
  size_t i = 0;
  while (i < cap && buf[i] != '\0') ++i;
  return i;
}

}  // namespace

void test_writer_appends_and_reports_size(void) {
  char buf[64];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_TRUE(w.raw("{\"a\":"));
  TEST_ASSERT_TRUE(w.kvInt("b", 42));
  TEST_ASSERT_TRUE(w.ch('}'));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_EQUAL_STRING("{\"a\":\"b\":42}", buf);
  TEST_ASSERT_EQUAL_UINT(strlen("{\"a\":\"b\":42}"), w.size());
  TEST_ASSERT_EQUAL_STRING(buf, w.c_str());
}

// cap is exactly len + 1: the append fits, one byte shorter does not.
void test_writer_exact_fit(void) {
  char buf[6];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.raw("12345"));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_EQUAL_STRING("12345", buf);

  char tight[6];
  api::Writer t(tight, sizeof(tight));
  TEST_ASSERT_TRUE(t.raw("1234"));
  TEST_ASSERT_FALSE(t.raw("56"));  // needs 3 bytes, 1 left
  TEST_ASSERT_FALSE(t.ok());
}

void test_writer_refuses_overflow_and_keeps_buffer_intact(void) {
  char buf[12];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.raw("{\"k\":1"));
  const size_t mark = w.size();

  TEST_ASSERT_FALSE(w.raw(",\"toolong\":1234567890"));
  TEST_ASSERT_FALSE(w.ok());
  TEST_ASSERT_EQUAL_UINT(mark, usedBytes(buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("{\"k\":1", buf);  // untouched, still terminated
  TEST_ASSERT_EQUAL_UINT(sizeof(buf), 12);    // no write past cap
}

void test_writer_is_sticky_after_failure(void) {
  char buf[8];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.raw("1234"));
  TEST_ASSERT_FALSE(w.raw("5678"));
  // Nothing more gets through, and the buffer is still the prefix.
  TEST_ASSERT_FALSE(w.raw("x"));
  TEST_ASSERT_FALSE(w.ch(','));
  TEST_ASSERT_FALSE(w.kvInt("a", 1));
  TEST_ASSERT_EQUAL_STRING("1234", buf);
}

void test_writer_escapes_strings(void) {
  char buf[128];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.str("a\"b\\c"));
  TEST_ASSERT_TRUE(w.ok());
  TEST_ASSERT_EQUAL_STRING("\"a\\\"b\\\\c\"", buf);

  api::Writer n(buf, sizeof(buf));
  TEST_ASSERT_TRUE(n.str("line\nbreak"));
  TEST_ASSERT_EQUAL_STRING("\"line\\u000abreak\"", buf);

  TEST_ASSERT_TRUE(n.str(nullptr));
  TEST_ASSERT_EQUAL_STRING("\"line\\u000abreak\"\"\"", buf);
}

// A string that does not fit must not leave half a quoted value behind: the
// caller checks ok() and throws the response away, but the buffer still has to
// be a clean prefix.
void test_writer_string_rolls_back_when_it_does_not_fit(void) {
  char buf[16];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.raw("{\"a\":"));
  const size_t mark = w.size();

  TEST_ASSERT_FALSE(w.str("0123456789abcdef"));
  TEST_ASSERT_FALSE(w.ok());
  TEST_ASSERT_EQUAL_UINT(mark, usedBytes(buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("{\"a\":", buf);
}

void test_writer_fmt_truncation_is_rejected(void) {
  char buf[16];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.raw("["));
  const size_t mark = w.size();

  // Would need 24 bytes of digits; the scratch buffer rejects it outright.
  TEST_ASSERT_FALSE(w.fmt("%0*d", 24, 7));
  TEST_ASSERT_FALSE(w.ok());
  TEST_ASSERT_EQUAL_UINT(mark, usedBytes(buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("[", buf);

  char small[8];
  api::Writer s(small, sizeof(small));
  TEST_ASSERT_TRUE(s.fmt("%d", 1234));  // 4 chars + NUL fits in 8
  TEST_ASSERT_EQUAL_STRING("1234", small);
  TEST_ASSERT_FALSE(s.fmt("%d", 123456));  // needs 7, only 3 free
  TEST_ASSERT_EQUAL_STRING("1234", small);
}

void test_writer_key_value_helpers(void) {
  char buf[128];
  api::Writer w(buf, sizeof(buf));
  TEST_ASSERT_TRUE(w.ch('{'));
  TEST_ASSERT_TRUE(w.kvBool("on", true));
  TEST_ASSERT_TRUE(w.ch(','));
  TEST_ASSERT_TRUE(w.kv("name", "starter"));
  TEST_ASSERT_TRUE(w.ch(','));
  TEST_ASSERT_TRUE(w.kvUInt("n", 4294967295ul));
  TEST_ASSERT_TRUE(w.ch(','));
  TEST_ASSERT_TRUE(w.kvFloat("v", 3.7f));
  TEST_ASSERT_TRUE(w.ch('}'));
  TEST_ASSERT_EQUAL_STRING("{\"on\":true,\"name\":\"starter\",\"n\":4294967295,\"v\":3.70}", buf);

  // The same without a single explicit comma, nested.
  api::Writer s(buf, sizeof(buf));
  s.obj();
  s.kvInt("a", -7);
  s.arr("b");
  s.value(0);
  s.value(4294967295ul);
  s.ch(']');
  s.obj("c");
  s.ch('}');
  s.arr("d");
  s.obj();
  s.ch('}');
  s.obj();
  s.ch('}');
  TEST_ASSERT_TRUE(s.raw("]}"));
  TEST_ASSERT_EQUAL_STRING("{\"a\":-7,\"b\":[0,4294967295],\"c\":{},\"d\":[{},{}]}", buf);
}
