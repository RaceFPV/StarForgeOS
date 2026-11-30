# 0001 - Multi-seat on a Session layer, TimingCore untouched

Status: accepted
Date: 2026-11-30

## Context

StarForgeOS counts laps with `TimingCore`: one pilot, one RX5808 on SPI, plus the
DMA ADC path, the Kalman filter, extremum tracking and the crossing state machine.
That logic took a long series of measurements to settle - filter choice, threshold
placement, hold times - and it is the only thing standing between a nice RSSI graph
and correct lap times.

The C5 daughterboard now delivers up to eight seats over UART. The obvious move is
to generalise `TimingCore` into an N-seat class. That is the wrong move:

- `TimingCore` also *is* the RF front end. N seats inside it means eight ADCs and
  eight RX5808s on the host - duplicating work the C5 already does, on a board that
  has neither the pins nor the PSRAM for it.
- Every consumer (web, LCD, settings, standalone mode - twelve files) would be
  rewritten at the same time as the logic that must not change.
- The single-RX5808 boards (NuclearCounter and friends) are proven. A refactor puts
  them at risk to serve a feature they cannot use.

## Decision

`TimingCore` stays exactly as it is: one seat, SPI, unchanged behaviour.

A `Session` layer sits above it and is what the UI and the web page read:

- **SPI mode**: `Session` has one seat, backed by `TimingCore`. The older boards run
  the same instructions they run today - the session is a view, not a second engine.
- **C5 mode**: `Session` has N seats fed by link events (`LEVELS`, `PASS`). The host
  performs no RF work; `TimingCore`'s sampling half is unused.

Compatibility rules that follow from this:

- Existing `TimingCore` getters stay. Seat 0 is reachable through them, so no
  external consumer of `/api/status` breaks.
- Web JSON gains a `seats[]` array; the old scalar fields remain, meaning seat 0.
- Settings stay single-seat; per-seat frequencies are additive keys, never a
  reinterpretation of existing ones (downgrade must stay safe).
- The LCD keeps its single-seat screen while `seats == 1`.

## Consequences

- Older boards cannot regress: their code path is unchanged, and the acceptance
  gate for this work is a byte-identical `/api/status` on the SPI path plus a
  matching crossing-test result.
- Two timing representations exist for a while. That is deliberate: one is proven,
  the other is new, and the session is the seam between them.
- RSSI history stays seat 0. Eight full histories would be ~400 KB, which this
  board does not have (PSRAM init already fails); the honest limit is documented
  rather than discovered at runtime.
- `TimingCore::begin()` still resets the RX5808 in C5 mode. Harmless, but it holds
  SPI pins and costs startup time; skipping it is a separate, later win.
