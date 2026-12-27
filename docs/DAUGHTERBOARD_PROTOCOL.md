# C5 Daughterboard Link

Wire protocol between StarForgeOS (host, ESP32-S3-Touch-LCD-2) and a StarForge
C5 daughterboard (RF front end, XIAO ESP32-C5).

Status: **draft for implementation**. Phase 1 targets four pilots; the frame and
message set already carry eight so the expansion is a configuration change, not
a protocol change.

## 1. Roles

| | Host (S3) | Daughterboard (C5) |
|---|---|---|
| Owns | UI, touch, web page, config, storage, wall clock | RF: retune, sampling, thresholds, lap detection |
| Never does | tune a receiver, detect a pass | render a seat, store a lap |

The C5 keeps the hard real-time work: it already samples eight seats at ~940 Hz
with a 30 ms median filter, which is why the S3 does not poll for levels at
1 kHz — passes arrive as events.

## 2. Electrical link

This harness deliberately matches FPVGate's, so a user can reflash either end
without touching a wire.

| FPVGate wiring | C5 RX ← host TX | C5 TX → host RX | FPVGate image |
|---|---|---|---|
| XIAO, standard | D7 / GPIO12 | D6 / GPIO11 | `c5mkaio` |
| **XIAO, legacy (this build)** | **D4 / GPIO23** | **D5 / GPIO24** | `xiaoc5` |
| Waveshare C5-Zero | GPIO4 | GPIO5 | `c5zero` |

Host side: FPVGate packages its XIAO-S3 boards on D3/D4 (GPIO4/5) and its
DevKitC-1 / S3-ETH boards on **GPIO43/44**. The Waveshare touch board follows the
latter, which is what this harness uses:

| signal | C5 (XIAO ESP32-C5) | Host (Waveshare S3) |
|---|---|---|
| C5 RX | **D4 = GPIO23** | TX = **GPIO43** (U0TXD) |
| C5 TX | **D5 = GPIO24** | RX = **GPIO44** (U0RXD) |
| power | **5V / VUSB** | 5V |
| ground | GND | GND |

- **Power the C5 from 5 V, never the host's 3V3 pin.** FPVGate documented a C5
  that never finished booting because the S3's regulator could not supply the
  radio's start-up burst. Signal pins remain 3.3 V logic only.
- 921600 8N1, no flow control — the same rate FPVGate uses.
- **GPIO43/44 are UART0 — the host console.** StarForgeOS logs there today and
  has no hardware UART driver at all. The console must move to USB Serial/JTAG
  (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`) before the link is usable, otherwise
  every `ESP_LOG` line is transmitted into the C5.
- The XIAO's own TX/RX silkscreen pads are D6/D7 (GPIO11/12); this harness uses
  the I2C-labelled D4/D5 instead, which is legal through the GPIO matrix.
- Reset noise: whichever UART instance lands on GPIO23/24 may also carry ROM
  console output at power-on. The framing already tolerates it (magic search plus
  CRC), so no special handling is required — but do not interpret the first line
  of bytes as a valid frame.

### Firmware must accept both XIAO wirings

FPVGate is standardising new boards on D6/D7 while keeping D4/D5 as legacy, and
refuses to flash an image built for the other wiring. To stay swappable, the C5
firmware here should open **both** candidate pairs (GPIO11/12 and GPIO23/24) and
adopt whichever receives a valid frame — no build variant, no jumper. A board
then works on an old harness, a new one, or a DIY cable, and switching to
FPVGate needs only a reflash.

## 3. Frame

```
 offset  size  field
   0      1    0xA5        magic 1
   1      1    0x5A        magic 2
   2      1    VER         protocol version, currently 0x01
   3      1    TYPE        message type
   4      1    SEQ         host request id; node echoes it in replies
   5      1    LEN         payload bytes, 0..48
   6    LEN    PAYLOAD
 6+LEN    2    CRC16       little-endian, computed over VER..last payload byte
```

- CRC-16/CCITT-FALSE: poly `0x1021`, init `0xFFFF`, no reflection, xorout `0x0000`.
- Max frame 56 bytes. No byte stuffing; the receiver resynchronises by scanning
  for the magic pair and rejecting frames whose CRC fails.
- All multi-byte integers are **little-endian** except frequencies, which are
  big-endian to match how the C5 already stores them internally.
- Unknown TYPE is answered with `NAK` and ignored otherwise.

## 4. Messages

### Host → daughterboard (0x01–0x7F)

| type | name | payload |
|---|---|---|
| 0x01 | `HELLO` | — |
| 0x02 | `SET_SEATS` | `count:u8`, then `freq:u16` × count |
| 0x03 | `SET_FREQ` | `seat:u8`, `freq:u16` |
| 0x04 | `SET_THRESHOLDS` | `seat:u8`, `enter:u8`, `exit:u8` |
| 0x05 | `ARM` | — |
| 0x06 | `DISARM` | — |
| 0x07 | `TIME_SYNC` | `host_us:u32` |
| 0x08 | `SET_REPORT` | `levels_hz:u8` (0 disables, default 10) |

`seat` is 0-based. `freq` is MHz, 5000–6000; out-of-range is answered `NAK`.
Thresholds use the same 0–255 level scale the C5 already reports, so a measured
floor of 60 and signal of 100 map directly.

### Daughterboard → host (0x80–0xFF)

| type | name | payload |
|---|---|---|
| 0x81 | `HELLO_ACK` | `proto:u8`, `fw:u8×3`, `seats_max:u8`, `seats_active:u8`, `caps:u16`, `link:u8` |
| 0x82 | `PASS` | `seat:u8`, `flags:u8`, `enter_us:u32`, `exit_us:u32`, `peak:u8` |
| 0x83 | `LEVELS` | `count:u8`, then (`seat:u8`, `rssi:u8`) × count |
| 0x84 | `STATUS` | `state:u8`, `code:u8` |
| 0x85 | `TIME_SYNC_ACK` | `host_us:u32` (echoed), `node_us:u32` |
| 0x86 | `NAK` | `code:u8` |

`link` reports which UART pair the node adopted: `0` = GPIO11/12 (D6/D7,
FPVGate standard), `1` = GPIO23/24 (D4/D5, legacy), `2` = other/unknown. The
settings page shows it, so a mis-wired harness is obvious instead of silent —
this matters because the harness pinout is expected to change.

`PASS.enter_us` is the moment the level crossed ENTER (the gate break) and is the
value lap timing uses; `exit_us` closes the pass. `peak` is the maximum level
during the pass. `flags` bit 0 = pass was closed by timeout rather than an EXIT
crossing.

## 5. Timing

The host owns the wall clock; the C5 owns a free-running microsecond counter.

1. Host sends `TIME_SYNC` every 5 s with its own `host_us`.
2. Node replies `TIME_SYNC_ACK` echoing `host_us` and stamping `node_us` at the
   moment of reply.
3. Host computes `offset = node_us - (host_us + rtt/2)`, keeping the
   **minimum-RTT sample** of the last eight, which rejects scheduling jitter.
4. A `PASS` is placed on the host clock as `enter_us + offset`.

At 921600 baud the frame is ~14 bytes, so RTT is dominated by the node's 10 ms
report tick, not the wire; expect sub-millisecond agreement once that tick is
bypassed for sync replies (they are answered immediately).

## 6. Host behaviour

**Boot**
1. Install the console on USB Serial/JTAG and the UART driver on GPIO43/44.
2. Send `HELLO` every 500 ms, up to 10 s.
3. On `HELLO_ACK`: check `proto` matches, then `SET_SEATS(count, freqs[])`,
   `SET_THRESHOLDS` per seat, `SET_REPORT(10)`, `TIME_SYNC`.

**Steady state**
- Forward touch/web changes as `SET_FREQ` / `SET_THRESHOLDS`.
- Consume `LEVELS` for the RSSI bars; consume `PASS` for laps.
- Re-`TIME_SYNC` every 5 s.

**Loss**
- Three consecutive unanswered requests → mark the board lost, show
  *No RF board* in the UI, keep retrying `HELLO` every 2 s.
- A `NAK` puts the offending control back to its previous value and surfaces the
  code in the settings page; it never silently applies.

## 7. Daughterboard behaviour

- UART1 on GPIO23 (RX) / GPIO24 (TX), 921600, 8N1, installed explicitly with
  `uart_set_pin()` — do not rely on UART1 defaults, which are a different pair.
- Both transports stay live: the USB CDC RotorHazard node protocol is unchanged,
  and the UART link is additive. The sampler runs regardless of which transport
  is in use, so a board can serve a RotorHazard server over USB and a
  StarForgeOS host over UART without a mode switch.
- `SET_SEATS(count, …)` sets `active_seats` at runtime, 1–8. Dwell time scales
  with it: four seats roughly doubles the per-seat rate on a C5.
- Emits `PASS` for every active seat, and `LEVELS` at the requested rate (10 Hz
  is enough for a bar graph; it is not a sampling rate).
- Replies to `TIME_SYNC` immediately, outside the sampler tick.
- If no host traffic arrives for 5 s, stop `LEVELS` but keep sampling and keep
  `PASS` (a host may reconnect mid-race).

## 8. Phases

| phase | scope | exit criteria |
|---|---|---|
| **P0** | Console move, UART link, **dual-pair auto-detect**, `HELLO`/`HELLO_ACK`, version shown in UI | Host reports `C5 fw 2.3.x, 8 seats` on the settings page; survives 100 plug/unplug cycles without a stuck state |
| **P1** | `SET_SEATS` (4), `SET_FREQ`, `LEVELS`, RSSI bars on touch + web | Four seats show live levels within 1 s of boot; level noise matches the C5's own measurement (sd < 1 count) |
| **P2** | `SET_THRESHOLDS`, `ARM`, `PASS`, lap timing per seat | Four restarts of one VTX produce exactly four laps, zero phantom laps in 100 s of steady carrier — the same test the C5 passes standalone |
| **P3** | 8 seats, hot-plug recovery, `STATUS`/`NAK` surfacing | 8 seats at ~940 Hz/seat with no dropped passes over 10 minutes |

## 9. Open items

- **Power**: the XIAO must be fed from the host board (5 V pin or 3V3). Confirm
  the Waveshare regulator has headroom for the C5's retune current spikes.
- **Antenna**: SMA pigtail vs the XIAO's onboard/U.FL antenna changes received
  levels substantially; re-measure thresholds on the final mechanical build.
- **Web seat model**: the web page currently assumes one receiver; the four-seat
  list is a template/JS change, not a protocol one.
- **timing_core**: today it fuses one ADC stream. It needs a seat-source
  interface with two implementations — local SPI RX5808 (kept for boards without
  a daughterboard) and this UART link. That is the largest host-side change.

## 10. Decision log

| decision | rationale |
|---|---|
| Native protocol, no RotorHazard frames | the host is not a RotorHazard server and should not carry that vocabulary |
| UART0 used for the link, console moved to USB-JTAG | matches the existing harness wiring; USB-JTAG is already how the board flashes |
| Frequencies as plain MHz, not band/channel | one representation, no table duplication; band is a UI concern |
| Passes as events with node timestamps | 1 kHz polling over UART is impossible; the node already detects passes |
| Both transports live on the C5 | one firmware serves RotorHazard over USB and StarForgeOS over UART |
| Two XIAO UART pairs auto-detected | FPVGate standardised on D6/D7 but keeps D4/D5 as legacy and refuses cross-wiring images; listening on both keeps a flashed board swappable either way |
| Harness mirrors FPVGate's pin choices | a user can replace the software on either end without rewiring; the host pins follow FPVGate's DevKitC/ETH convention (GPIO43/44) |
| 5 V from the host, not 3V3 | the C5's radio start-up burst exceeds the S3 regulator's capacity — FPVGate hit exactly this |
| Dual-pair detection in P0, not P3 | the harness pinout is expected to move to FPVGate's D6/D7 standard, so making the firmware indifferent first turns that change into a solder joint instead of a code change |
| FPVGate C5MK host compatibility | `SfLink` auto-detects either native `sflink` (`HELLO`/`HELLO_ACK`) or Louis Hitchcock's FPVGate C5MK wire protocol (`Q`/`S`, `G`, `P`, binary `0xA5 'M'` scan records, implemented with written permission). Native `sflink` is preferred for `sf-*` boards; when a C5MK node answers `Q`, StarForgeOS streams its 10-bit RSSI through StarForge's own decimated rolling median (`SeatSmoother`) and hysteresis peak-plateau pass detector (`SeatPassDetector`) timed on the C5's `t0_us + dt_us` clock, surfacing `"proto":"c5mk"` in `/api/status` so `Session`, calibration, web UI, and LCD UI work unchanged |
| StarForge board names on the C5MK link | starforge-legacy ≥ 2.3.0 answers `Q` with `S,…,2,<version>,sf-*` (wire protocol 2, StarForge board id); the host defers C5MK adoption for `sf-*` boards and fires an immediate `HELLO` so they upgrade to native `sflink`, and `inferLinkPair()` maps `sf-xiaoc5` to the legacy pair so the status line names the right wiring |
