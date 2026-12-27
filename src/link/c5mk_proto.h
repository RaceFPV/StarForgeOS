#pragma once
// FPVGate C5MK UART wire-protocol codec and StarForge host-side seat pipeline.
//
// Wire format compatibility with Louis Hitchcock's FPVGate C5MK firmware
// (Q/P/G text commands with *HH XOR checksum, S status lines, and 0xA5 'M'
// binary scan records with CRC-8 poly 0x07), implemented with written
// permission from Louis Hitchcock for cross-compatibility.
//
// Because C5MK streams raw 10-bit RSSI samples over UART without node-side
// lap detection, this header pairs the wire codec with StarForge's own
// decimated rolling median smoother and hysteresis peak-plateau pass detector.
//
// Pure C++ with no Arduino or ESP-IDF dependencies so pio test -e native
// exercises every parser, smoother and detector path on the host.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "link/frame.h"

namespace c5mk {

constexpr uint8_t kSync = 0xA5;
constexpr uint8_t kTypeMulti = 'M';
constexpr uint8_t kMaxSlots = 8;
constexpr uint8_t kRecordMin = 7;
constexpr uint8_t kRecordMax = 7 + 4 * kMaxSlots;  // 39 (never collides with sflink 0x5A = 90)
constexpr uint8_t kDefaultGain = 30;
constexpr uint16_t kSampleFailedBit = 0x8000u;
constexpr uint16_t kSampleValueMask = 0x03FFu;

inline uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t c = 0;
  for (size_t i = 0; i < len; ++i) {
    c ^= data[i];
    for (int b = 0; b < 8; ++b) {
      c = (c & 0x80u) ? static_cast<uint8_t>((c << 1) ^ 0x07u)
                      : static_cast<uint8_t>(c << 1);
    }
  }
  return c;
}

inline uint8_t xorChecksum(const char* s, size_t len) {
  uint8_t x = 0;
  for (size_t i = 0; i < len; ++i) x ^= static_cast<uint8_t>(s[i]);
  return x;
}

inline int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

inline uint8_t popcount8(uint8_t m) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < 8; ++i) {
    if (m & (1u << i)) ++n;
  }
  return n;
}

// Wrap a text payload as "<payload>*<HH>\n". If leadingNewline is true, prefix
// '\n' so a stock C5MK node flushes any preceding binary HELLO bytes before
// parsing the command.
inline size_t encodeLine(const char* payload, char* out, size_t cap,
                         bool leadingNewline = false) {
  if (!payload || !out) return 0;
  const size_t n = std::strlen(payload);
  const size_t extra = leadingNewline ? 1 : 0;
  if (extra + n + 5 > cap) return 0;
  size_t pos = 0;
  if (leadingNewline) out[pos++] = '\n';
  std::memcpy(out + pos, payload, n);
  pos += n;
  const uint8_t sum = xorChecksum(payload, n);
  static const char kHex[] = "0123456789ABCDEF";
  out[pos++] = '*';
  out[pos++] = kHex[(sum >> 4) & 0x0F];
  out[pos++] = kHex[sum & 0x0F];
  out[pos++] = '\n';
  out[pos] = '\0';
  return pos;
}

inline size_t encodeQuery(char* out, size_t cap, bool leadingNewline = false) {
  return encodeLine("Q", out, cap, leadingNewline);
}

inline size_t encodeGain(uint8_t gain, char* out, size_t cap) {
  char body[16];
  const int n = std::snprintf(body, sizeof(body), "G,%u", (unsigned)gain);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(body)) return 0;
  return encodeLine(body, out, cap, false);
}

inline size_t encodeScanList(const uint16_t* mhz, uint8_t count,
                             char* out, size_t cap) {
  if (!mhz || !out) return 0;
  char body[64];
  size_t pos = 0;
  body[pos++] = 'P';
  for (uint8_t i = 0; i < kMaxSlots; ++i) {
    const uint16_t f = (i < count) ? mhz[i] : 0;
    const int n = std::snprintf(body + pos, sizeof(body) - pos, ",%u", (unsigned)f);
    if (n <= 0 || pos + static_cast<size_t>(n) >= sizeof(body)) return 0;
    pos += static_cast<size_t>(n);
  }
  return encodeLine(body, out, cap, false);
}

struct StatusMsg {
  uint16_t freq = 0;
  int16_t gain = -1;
  char state[16] = {};
  uint8_t firmware = 0;
  char version[24] = {};
  char board[16] = {};
};

struct ScanRecord {
  uint8_t seq = 0;
  uint32_t t0_us = 0;
  uint8_t mask = 0;
  uint16_t value[kMaxSlots] = {};
  uint16_t dt_us[kMaxSlots] = {};
};

struct SingleSample {
  uint8_t seq = 0;
  uint16_t rssi10 = 0;
};

inline void parseSemver(const char* ver, uint8_t* major, uint8_t* minor,
                        uint8_t* patch) {
  unsigned a = 0, b = 0, c = 0;
  if (ver && ver[0]) {
    if (ver[0] == 'v' || ver[0] == 'V') ++ver;
    std::sscanf(ver, "%u.%u.%u", &a, &b, &c);
  }
  if (major) *major = static_cast<uint8_t>(a > 255 ? 255 : a);
  if (minor) *minor = static_cast<uint8_t>(b > 255 ? 255 : b);
  if (patch) *patch = static_cast<uint8_t>(c > 255 ? 255 : c);
}

inline uint8_t inferLinkPair(const char* board) {
  if (!board) return sflink::LINK_PAIR_OTHER;
  if (std::strcmp(board, "c5mkaio") == 0) return sflink::LINK_PAIR_STANDARD;
  // starforge-legacy >= 2.3.0 advertises the StarForge board names (sf-*) in S
  if (std::strcmp(board, "xiaoc5") == 0 || std::strcmp(board, "sf-xiaoc5") == 0)
    return sflink::LINK_PAIR_LEGACY;
  return sflink::LINK_PAIR_OTHER;  // c5zero / sf-c5zero / sf-c5: GPIO4-5 or unknown
}

inline bool isStarForgeBoard(const char* board) {
  return board && std::strncmp(board, "sf-", 3) == 0;
}

inline bool parseStatusPayload(const char* payload, StatusMsg* out) {
  if (!payload || !out || payload[0] != 'S' || payload[1] != ',') return false;
  *out = StatusMsg();

  // S,<mhz>,<gain>,<state>[,<fw>[,<version>[,<board>]]]
  const char* p = payload + 2;
  int field = 0;
  while (p) {
    const char* comma = std::strchr(p, ',');
    const size_t len = comma ? static_cast<size_t>(comma - p) : std::strlen(p);
    char tok[32];
    const size_t copy = len < sizeof(tok) - 1 ? len : sizeof(tok) - 1;
    std::memcpy(tok, p, copy);
    tok[copy] = '\0';

    switch (field) {
      case 0:
        out->freq = static_cast<uint16_t>(std::strtoul(tok, nullptr, 10));
        break;
      case 1:
        out->gain = static_cast<int16_t>(std::strtol(tok, nullptr, 10));
        break;
      case 2:
        std::strncpy(out->state, tok, sizeof(out->state) - 1);
        out->state[sizeof(out->state) - 1] = '\0';
        break;
      case 3:
        out->firmware = static_cast<uint8_t>(std::strtoul(tok, nullptr, 10));
        break;
      case 4:
        std::strncpy(out->version, tok, sizeof(out->version) - 1);
        out->version[sizeof(out->version) - 1] = '\0';
        break;
      case 5:
        std::strncpy(out->board, tok, sizeof(out->board) - 1);
        out->board[sizeof(out->board) - 1] = '\0';
        break;
      default:
        break;
    }
    ++field;
    p = comma ? (comma + 1) : nullptr;
  }
  return field >= 3 && out->state[0] != '\0';
}

inline bool parseSinglePayload(const char* payload, SingleSample* out) {
  if (!payload || !out || payload[0] != 'R' || payload[1] != ',') return false;
  const char* comma = std::strchr(payload + 2, ',');
  if (!comma) return false;
  unsigned long seq = std::strtoul(payload + 2, nullptr, 10);
  unsigned long rssi = std::strtoul(comma + 1, nullptr, 10);
  if (rssi > 1023) rssi = 1023;
  out->seq = static_cast<uint8_t>(seq & 0xFFu);
  out->rssi10 = static_cast<uint16_t>(rssi);
  return true;
}

// Byte-at-a-time decoder for the mixed C5MK stream (ASCII status/sample lines
// plus 0xA5 'M' binary scan records). Safely rejects StarForge's 0xA5 0x5A
// frames at byte 2 (0x5A = 90 > kRecordMax = 39).
class Decoder {
 public:
  enum class Event : uint8_t {
    None = 0,
    Status,
    Scan,
    Single,
  };

  static constexpr size_t kMaxLine = 112;

  void reset() {
    rec_pos_ = 0;
    line_pos_ = 0;
    line_overflow_ = false;
  }

  Event feed(uint8_t b) {
    if (rec_pos_ > 0) {
      return feedBinary(b);
    }
    if (b == kSync) {
      // 0xA5 cannot appear in an ASCII line; begin binary scan capture and
      // flush any partial text buffer.
      line_pos_ = 0;
      line_overflow_ = false;
      rec_[0] = b;
      rec_pos_ = 1;
      return Event::None;
    }
    return feedText(b);
  }

  const StatusMsg& status() const { return status_; }
  const ScanRecord& scan() const { return scan_; }
  const SingleSample& single() const { return single_; }

 private:
  Event feedBinary(uint8_t b) {
    rec_[rec_pos_++] = b;

    if (rec_pos_ == 2) {
      if (b < kRecordMin || b > kRecordMax) {
        // Not a C5MK scan record (e.g. sflink's 0xA5 0x5A has b = 90).
        rec_pos_ = 0;
        if (b == kSync) {
          rec_[0] = b;
          rec_pos_ = 1;
        }
        return Event::None;
      }
      return Event::None;
    }

    if (rec_pos_ == 3) {
      if (b != kTypeMulti) {
        rec_pos_ = 0;
        if (b == kSync) {
          rec_[0] = b;
          rec_pos_ = 1;
        }
        return Event::None;
      }
      return Event::None;
    }

    const size_t len = rec_[1];
    const size_t total = len + 3;  // sync + len + payload[len] + crc8
    if (rec_pos_ < total) return Event::None;

    rec_pos_ = 0;
    if (crc8(rec_ + 1, len + 1) != rec_[len + 2]) {
      return Event::None;
    }

    const uint8_t mask = rec_[8];
    const uint8_t slots = popcount8(mask);
    if (len != static_cast<size_t>(7u + 4u * slots)) {
      return Event::None;
    }

    scan_ = ScanRecord();
    scan_.seq = rec_[3];
    scan_.t0_us = static_cast<uint32_t>(rec_[4]) |
                  (static_cast<uint32_t>(rec_[5]) << 8) |
                  (static_cast<uint32_t>(rec_[6]) << 16) |
                  (static_cast<uint32_t>(rec_[7]) << 24);
    scan_.mask = mask;
    size_t pos = 9;
    for (uint8_t i = 0; i < kMaxSlots; ++i) {
      if (!(mask & (1u << i))) continue;
      scan_.value[i] = static_cast<uint16_t>(rec_[pos] | (rec_[pos + 1] << 8));
      scan_.dt_us[i] = static_cast<uint16_t>(rec_[pos + 2] | (rec_[pos + 3] << 8));
      pos += 4;
    }
    return Event::Scan;
  }

  Event feedText(uint8_t b) {
    if (b == '\r') return Event::None;
    if (b == '\n') {
      const size_t n = line_pos_;
      const bool bad = line_overflow_;
      line_pos_ = 0;
      line_overflow_ = false;
      if (bad || n < 4 || line_[n - 3] != '*') return Event::None;
      const int hi = hexNibble(line_[n - 2]);
      const int lo = hexNibble(line_[n - 1]);
      if (hi < 0 || lo < 0) return Event::None;
      const uint8_t want = static_cast<uint8_t>((hi << 4) | lo);
      const size_t plen = n - 3;
      if (xorChecksum(line_, plen) != want) return Event::None;
      line_[plen] = '\0';
      if (line_[0] == 'S' && parseStatusPayload(line_, &status_)) {
        return Event::Status;
      }
      if (line_[0] == 'R' && parseSinglePayload(line_, &single_)) {
        return Event::Single;
      }
      return Event::None;
    }
    if (b < 0x20 || b > 0x7E) {
      line_pos_ = 0;
      line_overflow_ = false;
      return Event::None;
    }
    if (line_pos_ >= kMaxLine) {
      line_overflow_ = true;
      return Event::None;
    }
    line_[line_pos_++] = static_cast<char>(b);
    return Event::None;
  }

  uint8_t rec_[kRecordMax + 3] = {};
  size_t rec_pos_ = 0;
  char line_[kMaxLine + 1] = {};
  size_t line_pos_ = 0;
  bool line_overflow_ = false;
  StatusMsg status_;
  ScanRecord scan_;
  SingleSample single_;
};

// StarForge decimated rolling median smoother for raw 10-bit C5MK samples.
// Uses the same simple insertion-sort median pattern as starforge-legacy's
// C5SeatSampler, spaced at 3 ms per slot (31 slots ~= 93 ms) so single-sample
// hop glitches are discarded while real gate crossings track cleanly.
class SeatSmoother {
 public:
  static constexpr uint8_t kWindowN = 31;
  static constexpr uint32_t kStepUs = 3000;  // 31 * 3 ms = 93 ms

  void reset() {
    count_ = 0;
    head_ = 0;
    last_push_us_ = 0;
    last_rssi8_ = 1;
  }

  // Push a 10-bit sample (0..1023) taken at sampleUs; returns smoothed 0..255
  // level (clamped 2..254 for a live seat so it never collides with the
  // untuned sentinel 1).
  uint8_t push(uint16_t raw10, uint32_t sampleUs) {
    if (raw10 > 1023) raw10 = 1023;
    // A daughterboard reboot restarts its microsecond clock. Without this the
    // delta goes hugely negative and every sample is ignored, freezing the
    // level for good - start a fresh window instead.
    if (count_ != 0 && static_cast<int32_t>(sampleUs - last_push_us_) < -100000) {
      reset();
    }
    if (count_ == 0 ||
        static_cast<int32_t>(sampleUs - last_push_us_) >= static_cast<int32_t>(kStepUs)) {
      buf_[head_] = raw10;
      head_ = static_cast<uint8_t>((head_ + 1) % kWindowN);
      if (count_ < kWindowN) ++count_;
      last_push_us_ = sampleUs;

      uint16_t sorted[kWindowN];
      const uint8_t n = count_;
      for (uint8_t i = 0; i < n; ++i) sorted[i] = buf_[i];
      for (uint8_t i = 1; i < n; ++i) {
        const uint16_t key = sorted[i];
        int8_t j = static_cast<int8_t>(i) - 1;
        while (j >= 0 && sorted[j] > key) {
          sorted[j + 1] = sorted[j];
          --j;
        }
        sorted[j + 1] = key;
      }
      const uint16_t med10 = sorted[n / 2];
      uint8_t r8 = static_cast<uint8_t>(med10 >> 2);
      if (r8 < 2) r8 = 2;
      if (r8 > 254) r8 = 254;
      last_rssi8_ = r8;
    }
    return last_rssi8_;
  }

  uint8_t value() const { return last_rssi8_; }

 private:
  uint16_t buf_[kWindowN] = {};
  uint8_t count_ = 0;
  uint8_t head_ = 0;
  uint32_t last_push_us_ = 0;
  uint8_t last_rssi8_ = 1;
};

// StarForge hysteresis + peak-plateau pass detector (same state-machine rules
// as starforge-legacy's SeatEngine), timed on the C5's microsecond clock so
// UART jitter never reaches lap deltas.
class SeatPassDetector {
 public:
  static constexpr uint32_t kSettleUs = 250000;  // 250 ms post-retune guard
  static constexpr uint32_t kMergeUs = 50000;    // 50 ms multipath dip merge

  struct Pass {
    uint8_t peak = 0;
    uint32_t peak_us = 0;
  };

  void setThresholds(uint8_t enter, uint8_t exit) {
    enter_ = enter;
    exit_ = exit;
  }

  uint8_t enter() const { return enter_; }
  uint8_t exit() const { return exit_; }

  void reset(bool settle = true) {
    crossing_ = false;
    ending_ = false;
    pass_peak_ = 0;
    peak_first_us_ = 0;
    peak_last_us_ = 0;
    ending_us_ = 0;
    need_settle_ = settle;
    settle_started_ = false;
    settle_until_us_ = 0;
  }

  void clearCrossing() {
    crossing_ = false;
    ending_ = false;
    pass_peak_ = 0;
  }

  bool update(uint8_t rssi, uint32_t sampleUs, Pass* out) {
    if (need_settle_) {
      if (!settle_started_) {
        settle_started_ = true;
        settle_until_us_ = sampleUs + kSettleUs;
      }
      if (static_cast<int32_t>(sampleUs - settle_until_us_) < 0) {
        return false;
      }
      need_settle_ = false;
    }

    if (enter_ == 0) return false;

    if (!crossing_) {
      if (rssi >= enter_) {
        crossing_ = true;
        ending_ = false;
        pass_peak_ = rssi;
        peak_first_us_ = sampleUs;
        peak_last_us_ = sampleUs;
      }
      return false;
    }

    if (rssi > pass_peak_) {
      pass_peak_ = rssi;
      peak_first_us_ = sampleUs;
      peak_last_us_ = sampleUs;
    } else if (rssi + 1 >= pass_peak_) {
      peak_last_us_ = sampleUs;
    }

    if (rssi <= exit_) {
      if (!ending_) {
        ending_ = true;
        ending_us_ = sampleUs;
      } else if (static_cast<uint32_t>(sampleUs - ending_us_) >= kMergeUs) {
        if (out) {
          out->peak = pass_peak_;
          out->peak_us = peak_first_us_ + (peak_last_us_ - peak_first_us_) / 2;
        }
        crossing_ = false;
        ending_ = false;
        pass_peak_ = 0;
        return true;
      }
    } else {
      ending_ = false;
    }
    return false;
  }

 private:
  uint8_t enter_ = 137;
  uint8_t exit_ = 80;
  bool crossing_ = false;
  bool ending_ = false;
  uint8_t pass_peak_ = 0;
  uint32_t peak_first_us_ = 0;
  uint32_t peak_last_us_ = 0;
  uint32_t ending_us_ = 0;
  bool need_settle_ = true;
  bool settle_started_ = false;
  uint32_t settle_until_us_ = 0;
};

}  // namespace c5mk
