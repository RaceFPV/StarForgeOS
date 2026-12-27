// Bounded JSON writer.
//
// Every API response in this tree is built by appending into a fixed buffer.
// The old code did that with `len += snprintf(buf + len, sizeof(buf) - len,
// ...)` at each call site, which is the bug the host suite now pins: when a
// payload grows past the buffer, snprintf returns what it *would* have written
// and `len` walks off the end, so the next call gets a negative `size_t` and
// writes wherever it lands.
//
// This class makes the check once. An append that does not fit leaves the
// buffer exactly as it was, sets ok() false, and makes every later append a
// no-op, so a truncated JSON body can never be sent by accident.
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace api {

class Writer {
 public:
  Writer(char* buf, size_t cap) : buf_(buf), cap_(cap) {
    if (buf_ && cap_) buf_[0] = '\0';
  }

  bool ok() const { return ok_; }
  size_t size() const { return len_; }
  const char* c_str() const { return (buf_ && cap_) ? buf_ : ""; }

  // Append verbatim. Returns false when the text does not fit.
  bool raw(const char* s) {
    if (!ok_ || !s) return fail();
    return raw(s, std::strlen(s));
  }

  bool raw(const char* s, size_t n) {
    if (!ok_ || !s) return fail();
    if (n + 1 > cap_ - len_) return fail();
    std::memcpy(buf_ + len_, s, n);
    len_ += n;
    buf_[len_] = '\0';
    return true;
  }

  bool ch(char c) { return raw(&c, 1); }

  // printf-style append. The formatted text is built in a scratch buffer first
  // so an over-long result cannot leave a partial value in the output.
  bool fmt(const char* f, ...) {
    if (!ok_ || !f) return fail();
    char tmp[224];
    va_list ap;
    va_start(ap, f);
    const int n = vsnprintf(tmp, sizeof(tmp), f, ap);
    va_end(ap);
    if (n < 0) return fail();
    const bool truncated = static_cast<size_t>(n) >= sizeof(tmp);
    if (truncated) return fail();
    return raw(tmp, static_cast<size_t>(n));
  }

  // Append a JSON string literal, escaped. A null pointer writes "".
  bool str(const char* s) {
    if (!ok_) return false;
    const size_t mark = len_;
    const bool was_ok = ok_;
    if (!ch('"')) return false;
    if (!s) s = "";
    for (const char* p = s; *p; ++p) {
      const unsigned char c = static_cast<unsigned char>(*p);
      bool step = true;
      if (c == '"') {
        step = raw("\\\"");
      } else if (c == '\\') {
        step = raw("\\\\");
      } else if (c < 0x20) {
        step = fmt("\\u%04x", static_cast<unsigned>(c));
      } else {
        step = ch(static_cast<char>(c));
      }
      if (!step) break;
    }
    if (ok_ && ch('"')) return true;
    // Roll the partial string back; the writer stays failed.
    ok_ = was_ok;
    len_ = mark;
    if (buf_ && cap_) buf_[len_] = '\0';
    return fail();
  }

  // "key":
  bool key(const char* k) { return str(k) && ch(':'); }

  bool kv(const char* k, const char* v) { return key(k) && str(v); }
  bool kvInt(const char* k, long v) { return key(k) && fmt("%ld", v); }
  bool kvUInt(const char* k, unsigned long v) { return key(k) && fmt("%lu", v); }
  bool kvBool(const char* k, bool v) { return key(k) && raw(v ? "true" : "false"); }
  bool kvFloat(const char* k, double v) { return key(k) && fmt("%.2f", v); }

  // Writes "," unless `first` is true. Flip `first` afterwards.
  bool sep(bool first) { return first ? true : ch(','); }

 private:
  bool fail() {
    ok_ = false;
    return false;
  }

  char* buf_;
  size_t cap_;
  size_t len_ = 0;
  bool ok_ = true;
};

}  // namespace api
