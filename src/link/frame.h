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

// How long the peer has been silent. `last_rx_ms` is stamped by another task and
// may be a hair ahead of `now_ms`; that is "just heard", not 49 days ago.
inline uint32_t silentMs(uint32_t now_ms, uint32_t last_rx_ms) {
  const int32_t d = static_cast<int32_t>(now_ms - last_rx_ms);
  return d > 0 ? static_cast<uint32_t>(d) : 0;
}

// Encodes a complete frame. Returns bytes written, or 0 on overflow.
inline size_t encode(uint8_t type, uint8_t seq, const uint8_t* payload, uint8_t len,
                     uint8_t* out, size_t cap) {
  if (len > MAX_PAYLOAD) return 0;
  // A non-zero length with no payload used to be skipped by the memcpy below:
  // the frame then carried uninitialised stack bytes with a valid-looking CRC.
  if (len && !payload) return 0;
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

// ---- message payloads ------------------------------------------------------
// The layouts are the table in docs/DAUGHTERBOARD_PROTOCOL.md. They live here,
// next to the framing, so a host test can round-trip every message instead of
// trusting two hand-written byte offsets in sf_link.cpp to stay in step.

// Host -> daughterboard. Each returns the payload length, or 0 if it does not
// fit the buffer (or the arguments are out of range).

// {count, mhz_hi, mhz_lo} x count. Frequencies are big-endian on the wire.
inline uint8_t setSeatsPayload(uint8_t* out, uint8_t cap, const uint16_t* mhz, uint8_t count) {
  if (!out || !mhz || count == 0 || count > 8) return 0;
  const uint8_t need = static_cast<uint8_t>(1 + count * 2);
  if (cap < need) return 0;
  out[0] = count;
  for (uint8_t i = 0; i < count; ++i) {
    out[1 + i * 2] = static_cast<uint8_t>(mhz[i] >> 8);
    out[2 + i * 2] = static_cast<uint8_t>(mhz[i] & 0xFF);
  }
  return need;
}

// {seat, mhz_hi, mhz_lo}
inline uint8_t setFreqPayload(uint8_t* out, uint8_t cap, uint8_t seat, uint16_t mhz) {
  if (!out || cap < 3) return 0;
  out[0] = seat;
  out[1] = static_cast<uint8_t>(mhz >> 8);
  out[2] = static_cast<uint8_t>(mhz & 0xFF);
  return 3;
}

// {seat, enter, exit}
inline uint8_t setThresholdsPayload(uint8_t* out, uint8_t cap, uint8_t seat, uint8_t enter,
                                    uint8_t exit) {
  if (!out || cap < 3) return 0;
  out[0] = seat;
  out[1] = enter;
  out[2] = exit;
  return 3;
}

// host_us, little-endian.
inline uint8_t timeSyncPayload(uint8_t* out, uint8_t cap, uint32_t host_us) {
  if (!out || cap < 4) return 0;
  out[0] = static_cast<uint8_t>(host_us);
  out[1] = static_cast<uint8_t>(host_us >> 8);
  out[2] = static_cast<uint8_t>(host_us >> 16);
  out[3] = static_cast<uint8_t>(host_us >> 24);
  return 4;
}

// Daughterboard -> host.

inline uint32_t readU32Le(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// HELLO_ACK: proto, fw x3, seats_max, seats_active, caps:u16, link.
struct HelloAck {
  uint8_t proto = 0;
  uint8_t fw_major = 0;
  uint8_t fw_minor = 0;
  uint8_t fw_patch = 0;
  uint8_t seats_max = 0;
  uint8_t seats_active = 0;
  uint16_t caps = 0;
  uint8_t link = 0;
};

inline bool decodeHelloAck(const uint8_t* p, uint8_t len, HelloAck* out) {
  if (!p || !out || len < 9) return false;
  out->proto = p[0];
  out->fw_major = p[1];
  out->fw_minor = p[2];
  out->fw_patch = p[3];
  out->seats_max = p[4];
  out->seats_active = p[5];
  out->caps = static_cast<uint16_t>(p[6] | (static_cast<uint16_t>(p[7]) << 8));
  out->link = p[8];
  return true;
}

// PASS: seat, flags, enter_us:u32, exit_us:u32, peak. enter_us is the gate
// break on the node's clock and is what lap timing must use.
struct Pass {
  uint8_t seat = 0;
  uint8_t flags = 0;
  uint32_t enter_us = 0;
  uint32_t exit_us = 0;
  uint8_t peak = 0;
};

inline bool decodePass(const uint8_t* p, uint8_t len, Pass* out) {
  if (!p || !out || len < 11 || p[0] >= 8) return false;
  out->seat = p[0];
  out->flags = p[1];
  out->enter_us = readU32Le(p + 2);
  out->exit_us = readU32Le(p + 6);
  out->peak = p[10];
  return true;
}

// LEVELS: count, then (seat, rssi) x count. Writes up to 8 entries into levels
// (which must hold 8). Returns the number of entries written, or -1 when the
// payload is too short for the count it claims (the caller counts that as a
// bad frame). A count of 0 is a valid, empty frame.
inline int decodeLevels(const uint8_t* p, uint8_t len, uint8_t* levels) {
  if (!p || !levels || len < 1) return -1;
  const uint8_t count = p[0];
  // Count explicitly: `1 + count * 2` truncated to uint8_t wrapped at count >= 128
  // (128 -> 1), letting a one-byte payload pass and read stale bytes.
  if (count > 8 || len < 1u + 2u * count) return -1;
  int valid = 0;
  for (uint8_t i = 0; i < count && i < 8; ++i) {
    const uint8_t seat = p[1 + i * 2];
    if (seat >= 8) continue;
    levels[seat] = p[2 + i * 2];
    ++valid;
  }
  return valid;
}

}  // namespace sflink
