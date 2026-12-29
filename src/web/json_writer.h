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
//
// Two extras keep the formatters short and the RAM small:
//   - the key helpers (kv*, obj, arr) insert the separating comma themselves, so
//     a formatter is a list of fields rather than a ladder of `if (!w.ch(','))`;
//   - a writer given a Sink hands the buffer over each time it fills, so a long
//     response (RSSI trace, race export) needs a few KB instead of one buffer
//     the size of the document.
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace api {

class Writer {
 public:
  // Takes a full buffer. Returning false (the client went away) fails the writer.
  using Sink = bool (*)(void* ctx, const char* data, size_t len);

  Writer(char* buf, size_t cap, Sink sink = nullptr, void* ctx = nullptr)
      : buf_(buf), cap_(cap), sink_(sink), ctx_(ctx) {
    if (buf_ && cap_) buf_[0] = '\0';
  }

  bool ok() const { return ok_; }
  size_t size() const { return len_; }  // bytes still in the buffer
  const char* c_str() const { return (buf_ && cap_) ? buf_ : ""; }

  // Append verbatim. Returns false when the text does not fit.
  bool raw(const char* s) {
    if (!ok_ || !s) return fail();
    return raw(s, std::strlen(s));
  }

  bool raw(const char* s, size_t n) {
    if (!ok_ || !s) return fail();
    if (n + 1 > cap_ - len_ && !(flush() && n + 1 <= cap_)) return fail();
    if (n == 0) return true;
    std::memcpy(buf_ + len_, s, n);
    len_ += n;
    buf_[len_] = '\0';
    last_ = s[n - 1];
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

  // "key": - preceded by a comma unless it opens an object or follows one.
  bool key(const char* k) { return comma() && str(k) && ch(':'); }

  bool kv(const char* k, const char* v) { return key(k) && str(v); }
  bool kvInt(const char* k, long v) { return key(k) && integer(v); }
  bool kvUInt(const char* k, unsigned long v) { return key(k) && uinteger(v); }
  bool kvBool(const char* k, bool v) { return key(k) && raw(v ? "true" : "false"); }
  bool kvFloat(const char* k, double v) { return key(k) && fmt("%.2f", v); }

  // Open an object: as an array element (no key) or as a member.
  bool obj() { return comma() && ch('{'); }
  bool obj(const char* k) { return key(k) && ch('{'); }
  bool arr(const char* k) { return key(k) && ch('['); }

  // Array element.
  bool value(unsigned long v) { return comma() && uinteger(v); }

  // Bare numbers. vsnprintf per sample dominated the export, so no printf here.
  bool uinteger(unsigned long v) {
    char tmp[20];
    size_t i = sizeof(tmp);
    do {
      tmp[--i] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v);
    return raw(tmp + i, sizeof(tmp) - i);
  }
  bool integer(long v) {
    if (v >= 0) return uinteger(static_cast<unsigned long>(v));
    return ch('-') && uinteger(0ul - static_cast<unsigned long>(v));
  }

 private:
  bool comma() {
    const bool first = last_ == '\0' || last_ == '{' || last_ == '[' || last_ == ',' || last_ == ':';
    return first ? ok_ : ch(',');
  }

  bool flush() {
    if (!sink_ || len_ == 0 || !sink_(ctx_, buf_, len_)) return false;
    len_ = 0;
    return true;
  }

  bool fail() {
    ok_ = false;
    return false;
  }

  char* buf_;
  size_t cap_;
  Sink sink_;
  void* ctx_;
  size_t len_ = 0;
  char last_ = '\0';  // last byte written, for comma(); survives a flush
  bool ok_ = true;
};

}  // namespace api
