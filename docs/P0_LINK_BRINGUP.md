# P0 — Link bring-up (implementation spec)

Companion to `docs/DAUGHTERBOARD_PROTOCOL.md`. Scope is deliberately narrow:
prove the wire, the framing and the discovery handshake, and surface the
daughterboard's identity in the UI. **No timing changes in P0** — `TimingCore` is
untouched, so a P0 regression can only be the link.

Target board: `BOARD_ESP32_S3_TOUCH` (Waveshare ESP32-S3-Touch-LCD-2).

## Starting facts (verified in the tree)

- `src/CMakeLists.txt` globs `${CMAKE_SOURCE_DIR}/src/*.cpp` recursively, and
  declares `INCLUDE_DIRS "."`, so a new `src/link/` directory compiles
  automatically and includes read as `link/frame.h`.
- The component's `REQUIRES` list has no UART driver — **add `esp_driver_uart`**.
- No console settings exist in `sdkconfig.s3-touch` or `sdkconfig.defaults`, so
  the console is at its default: **UART0 on GPIO43/44**, the pins the C5 is
  wired to.
- `test/` is documentation and a batch file, not a test framework. Do not
  pretend otherwise; P0 verification is on hardware plus the simulator below.

## Deliverables

### 1. Console off the link pins

In `sdkconfig.s3-touch` (and `sdkconfig.defaults`, so it applies everywhere):

```
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y
# CONFIG_ESP_CONSOLE_UART_DEFAULT is not set
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
```

Consequence to state in the commit message: logs move to the USB port, which is
also how this board is flashed, so nothing is lost.

### 2. Pin and feature configuration — `src/config/config.h`

Inside the `BOARD_ESP32_S3_TOUCH` block, beside the existing RX5808 pins:

```c
#define USE_C5_DAUGHTERBOARD  1
#define C5_LINK_TX_PIN       43    // U0TXD -> C5 RX (D4 / GPIO23)
#define C5_LINK_RX_PIN       44    // U0RXD <- C5 TX (D5 / GPIO24)
#define C5_LINK_BAUD         921600
```

Every other board keeps `USE_C5_DAUGHTERBOARD 0`; nothing in P0 may change
behaviour for boards without the flag.

### 3. Framing — `src/link/frame.h` (header-only, no ESP dependencies)

Pure functions so they can be reasoned about without hardware:

```c
namespace sflink {
  constexpr uint8_t  MAGIC0 = 0xA5, MAGIC1 = 0x5A, PROTO_VER = 0x01;
  constexpr size_t   MAX_PAYLOAD = 48;

  uint16_t crc16(const uint8_t* data, size_t len);   // CCITT-FALSE, poly 0x1021, init 0xFFFF

  // Writes a complete frame into out (capacity >= 8 + payload). Returns length, 0 on overflow.
  size_t encode(uint8_t type, uint8_t seq, const uint8_t* payload, uint8_t len, uint8_t* out, size_t cap);

  struct Decoder {           // byte-at-a-time resynchronising parser
    void push(uint8_t b);
    bool frame_ready(uint8_t& type, uint8_t& seq, uint8_t* payload, uint8_t& len);
    void reset();
  };
}
```

Decoder rules: hunt for `A5 5A`, then take VER/TYPE/SEQ/LEN, reject `LEN > 48`
immediately, verify CRC before emitting, and on any failure advance one byte
(the magic pair can legitimately appear inside binary garbage).

### 4. Link driver — `src/link/sf_link.h` / `.cpp`

```c
class SfLink {
 public:
  void begin();                       // uart_driver_install on C5_LINK_*, RX task
  void poll();                        // call from a 10 ms loop: timeouts, retries, discovery
  bool connected() const;
  struct Status {
    bool     connected;
    uint8_t  proto, fw_major, fw_minor, fw_patch;
    uint8_t  seats_max, seats_active, link_pair;   // link_pair: 0 = GPIO11/12, 1 = GPIO23/24
    uint32_t last_ack_ms;
    uint8_t  last_error;              // 0 = none, else NAK/status code
  };
  Status status() const;              // mutex-protected copy

  bool sendHello();
  bool setSeats(const uint16_t* mhz, uint8_t count);
  bool setFrequency(uint8_t seat, uint16_t mhz);
  bool setThresholds(uint8_t seat, uint8_t enter, uint8_t exit);
  bool arm(), disarm(), timeSync(uint32_t host_us);
};
```

Behaviour:
- **Discovery:** `HELLO` every 500 ms from `begin()` until `HELLO_ACK`, giving up
  the *attempt* after 10 s but retrying every 2 s indefinitely. A board plugged
  in later must connect without a reboot.
- **Loss:** three consecutive unanswered requests → `connected = false`, emit a
  single log line and a UI event; do not spam per timeout.
- **Reply matching:** accept a reply whose `SEQ` equals the outstanding request's
  `SEQ`; ignore others rather than failing.
- **Thread safety:** one mutex around UART writes; the RX task only ever decodes
  and posts to a queue. `poll()` runs on the existing main loop — no second
  timing-critical task in P0.
- **Version mismatch:** if `proto != PROTO_VER`, stay disconnected and surface
  `last_error` so the UI can say "C5 firmware too old/new".

### 5. Wiring into the app

- `src/main.cpp`: replace nothing — add alongside the existing global `TimingCore
  timing;`:
  ```c
  #if USE_C5_DAUGHTERBOARD
  static SfLink c5link;
  #endif
  ```
  call `c5link.begin()` during board init and `c5link.poll()` from the existing
  main loop, at the same cadence as other housekeeping.
- `src/ui/lcd_ui.cpp`: on the settings screen, one line:
  `RF board: C5 2.1.3 · 8 seats · link GPIO43/44` or `RF board: not found`.
  Read it from `c5link.status()`; do not block the UI thread on the link.
- `src/web/web_server.cpp`: add the same fields to whatever status JSON already
  exists (`connected`, `fw`, `seats_max`, `link_pair`). One object, not a new
  endpoint.

### 6. Node simulator — `scripts/node_sim.py`

P0 must be testable before the C5 side implements the protocol. A Python script
speaking the same frames over a USB-TTL adapter (or the C5's own USB port once
the node side exists):

- answers `HELLO` with `HELLO_ACK` (configurable version and seat count),
- accepts `SET_SEATS`, `SET_FREQ`, `SET_THRESHOLDS`, `ARM`, `DISARM`,
- can be told to drop replies for N seconds to exercise the loss path,
- prints every frame it sees, decoded.

This is the primary way to verify P0 without hardware dependencies, and it stays
useful afterwards as a protocol reference.

## Acceptance

1. With the simulator attached, the settings page shows the version, seat count
   and `GPIO43/44` within 1 s of boot.
2. Unplug the adapter → within 3 s the UI reads `RF board: not found`, exactly
   one log line at the transition.
3. Replug → reconnects in under 2 s, no reboot, no duplicate log spam.
4. Simulator set to protocol version 2 → stays disconnected and reports a
   version mismatch rather than pretending to work.
5. Loopback jumper on GPIO43↔44 (no node): discovery times out, no crash, no
   busy loop — confirm idle CPU is unchanged from a build with the flag off.
6. Builds clean for `esp32-s3-touch` **and** for a non-touch board with
   `USE_C5_DAUGHTERBOARD 0`, byte-for-byte behaviour unchanged on the latter.

## Out of scope (P1/P2, for context only)

- `TimingCore` stays single-pilot in P0. P1 introduces a seat array and a
  source abstraction (`INodeSource` with `LocalSpi` and `RemoteC5`), which is the
  invasive change — it should land after the link is trusted, not with it.
- Thresholds, `ARM`, pass events and `TIME_SYNC` are sent/received by the driver
  in P0 but not acted on; no lap changes.

## Order of work

1. Console move (buildable, no behaviour) → commit.
2. `frame.h` + a loopback sanity check → commit.
3. `SfLink` discovery path + `HELLO_ACK` handling → commit.
4. `node_sim.py` → verify acceptance 1–4.
5. UI + web status fields → verify acceptance 1 again on the real screen.
6. Non-touch build check (acceptance 6).
