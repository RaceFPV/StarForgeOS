# Testing

Two layers, because they answer different questions.

## 1. Host tests — pure logic, no hardware

```bash
pio test -e native
```

Runs in under a second. This is the layer that should grow: anything that can
be expressed without a board belongs here, because it runs on every change
instead of on the bench.

The units are header-only precisely so they can be tested this way:

| Unit | Covers |
|---|---|
| `src/config/bands.h` | band/channel tables, nearest match, Raceband stepping |
| `src/session/lap_timer.h` | lap acceptance, minimum lap, best/last, history ring |

Adding a case: put it in `test/test_native/test_<unit>.cpp` and register it in
`test/test_native/main.cpp` (PlatformIO's Unity runner does not generate a
`main()` on the native platform).

Rules the lap timer encodes — these came out of real failures on the bench:

- the first armed crossing starts the clock, it is not a lap;
- a crossing sooner than `MIN_LAP_TIME_MS` is a bounce, and **does not move the
  baseline** (moving it is what makes the next lap suspiciously short);
- the baseline never moves backwards: a duplicate or out-of-order frame must not
  corrupt the lap in progress;
- crossings before the race starts belong to no lap;
- lap timing runs on the node's clock, so a slow UART cannot stretch a lap.

## 2. On-device suites — real hardware

Each needs the matching board attached; they exercise pins, panel and Wi-Fi,
which cannot be faked:

```bash
pio test -e esp32-s3-touch        # runs test_lcd / test_wifi / test_hardware / test_timing
```

## 3. Build gate — every environment

`nuclearcounter` is the canary for the SF_MULTIPILOT build flag: if the
multipilot code leaks outside its guard, that build breaks first.

```bash
tools/build_all_envs.sh
```

Ten environments. Run it before any commit that touches shared code — the
`esp32-c6` link failure fixed in this pass had been sitting there because only
three environments were being built.

## What still needs a bench

No host test can tell you whether the receiver hears a quad. Those checks stay
manual, and the C5VTX rig is the tool for them:

- threshold calibration against a real noise floor (`docs/BENCH_LIMITS.md`);
- per-seat timing accuracy — one seat per run with `--own`, compare lap
  durations to the rig's truth crossings (a lap timer starts on the first
  crossing, so laps = crossings - 1);
- the LCD: values, layout, and that a tap opens the pilot screen.

Thresholds and AGC must never be tuned from bench distances: racers fly 1-2 ft
away, not 2 in.
