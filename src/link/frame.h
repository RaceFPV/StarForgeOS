#pragma once
// StarForge C5 daughterboard link - framing.
// Header-only and free of ESP dependencies so it can be reasoned about, and
// exercised, without hardware. Wire format: docs/DAUGHTERBOARD_PROTOCOL.md.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sflink {

constexpr uint8_t MAGIC0 = 0xA5;
constexpr uint8_t MAGIC1 = 0x5A;
constexpr uint8_t PROTO_VER = 0x01;

constexpr size_t HEADER_LEN = 6;   // magic(2) ver type seq len
constexpr size_t MAX_PAYLOAD = 48;
constexpr size_t MAX_FRAME = HEADER_LEN + MAX_PAYLOAD + 2;

// Host -> daughterboard
constexpr uint8_t T_HELLO = 0x01;
constexpr uint8_t T_SET_SEATS = 0x02;
constexpr uint8_t T_SET_FREQ = 0x03;
constexpr uint8_t T_SET_THRESHOLDS = 0x04;
constexpr uint8_t T_ARM = 0x05;
constexpr uint8_t T_DISARM = 0x06;
constexpr uint8_t T_TIME_SYNC = 0x07;
constexpr uint8_t T_SET_REPORT = 0x08;

// Daughterboard -> host
constexpr uint8_t T_HELLO_ACK = 0x81;
constexpr uint8_t T_PASS = 0x82;
constexpr uint8_t T_LEVELS = 0x83;
constexpr uint8_t T_STATUS = 0x84;
constexpr uint8_t T_TIME_SYNC_ACK = 0x85;
constexpr uint8_t T_NAK = 0x86;

// Which UART pair the node adopted (HELLO_ACK.link).
constexpr uint8_t LINK_PAIR_STANDARD = 0;  // GPIO11/12 (D6/D7)
constexpr uint8_t LINK_PAIR_LEGACY = 1;    // GPIO23/24 (D4/D5)
constexpr uint8_t LINK_PAIR_OTHER = 2;

inline uint16_t crc16(const uint8_t* data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; ++i) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021)
                           : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

// Encodes a complete frame. Returns bytes written, or 0 on overflow.
inline size_t encode(uint8_t type, uint8_t seq, const uint8_t* payload, uint8_t len,
                     uint8_t* out, size_t cap) {
  if (len > MAX_PAYLOAD) return 0;
  const size_t total = HEADER_LEN + len + 2;
  if (cap < total) return 0;

  out[0] = MAGIC0;
  out[1] = MAGIC1;
  out[2] = PROTO_VER;
  out[3] = type;
  out[4] = seq;
  out[5] = len;
  if (len && payload) std::memcpy(out + HEADER_LEN, payload, len);

  const uint16_t crc = crc16(out + 2, HEADER_LEN - 2 + len);
  out[HEADER_LEN + len] = static_cast<uint8_t>(crc & 0xFF);
  out[HEADER_LEN + len + 1] = static_cast<uint8_t>(crc >> 8);
  return total;
}

// Byte-at-a-time parser that resynchronises on the magic pair. Junk on the line
// (boot noise, a stale console burst, a half-written frame) costs bytes, never a
// false frame.
class Decoder {
 public:
  void reset() { len_ = 0; }

  // Feed one byte. Returns true when a complete, CRC-valid frame was decoded.
  bool push(uint8_t b) {
    if (len_ == sizeof(buf_)) drop(1);  // defensive; parse() consumes eagerly
    buf_[len_++] = b;
    return parse();
  }

  uint8_t type() const { return type_; }
  uint8_t seq() const { return seq_; }
  uint8_t ver() const { return ver_; }
  uint8_t len() const { return payload_len_; }
  const uint8_t* payload() const { return payload_; }

 private:
  void drop(size_t n) {
    if (n >= len_) {
      len_ = 0;
      return;
    }
    std::memmove(buf_, buf_ + n, len_ - n);
    len_ -= n;
  }

  bool parse() {
    for (;;) {
      if (len_ < 2) return false;

      if (buf_[0] != MAGIC0) { drop(1); continue; }
      if (buf_[1] != MAGIC1) { drop(buf_[1] == MAGIC0 ? 1 : 2); continue; }

      if (len_ < HEADER_LEN) return false;

      const uint8_t plen = buf_[5];
      if (plen > MAX_PAYLOAD) { drop(2); continue; }

      const size_t need = HEADER_LEN + plen + 2;
      if (len_ < need) return false;

      const uint16_t want = static_cast<uint16_t>(buf_[HEADER_LEN + plen]) |
                            static_cast<uint16_t>(buf_[HEADER_LEN + plen + 1]) << 8;
      if (crc16(buf_ + 2, HEADER_LEN - 2 + plen) != want) {
        drop(1);
        continue;
      }

      ver_ = buf_[2];
      type_ = buf_[3];
      seq_ = buf_[4];
      payload_len_ = plen;
      if (plen) std::memcpy(payload_, buf_ + HEADER_LEN, plen);
      drop(need);
      return true;
    }
  }

  uint8_t buf_[MAX_FRAME] = {};
  size_t len_ = 0;
  uint8_t ver_ = 0, type_ = 0, seq_ = 0, payload_len_ = 0;
  uint8_t payload_[MAX_PAYLOAD] = {};
};

}  // namespace sflink
