# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

`Heart.beat();` — Zephyr/nRF Connect SDK firmware for a festival wearable: a 34-LED
pixel heart (SK6812) that blinks in the wearer's real pulse rhythm. Heart data
arrives over BLE from a Polar H10 (standard Heart Rate Service). The MCU is a Seeed
XIAO nRF52840 (Zephyr board `xiao_ble`).

Authoritative project context lives in [HEARTBEAT_CONTEXT.md](HEARTBEAT_CONTEXT.md) —
hardware, pinout, LED geometry/coordinates, current-budget, and the open task. Read it
before any firmware change; everything below is the operational summary.

## Build & flash

```sh
west build -b xiao_ble        # build (requires nRF Connect SDK / Zephyr env, ZEPHYR_BASE set; target NCS ~2.5–2.7)
```

Flash via UF2: double-tap Reset → `XIAO-BOOT` drive mounts → copy `build/zephyr/zephyr.uf2`
onto it. (SWD also works.) There is no test suite — verification is on-device.

**Build will fail as-is:** [CMakeLists.txt](CMakeLists.txt) points to `src/main.c`, but the
source is currently at the repo root ([main.c](main.c)). Move it to `src/main.c` (the intended
layout) or update the `target_sources` path before building.

## Architecture

Single-file firmware ([main.c](main.c)) with two decoupled halves communicating through three
`volatile` shared variables (`target_period_ms`, `last_data_ms`, `have_link`):

1. **BLE Central → HRS data (interrupt/callback side).** `bt_scan` filters on the HRS UUID
   with `connect_if_match=1` → on connect, `bt_gatt_dm` discovery → `bt_hrs_client` subscribe.
   `hrs_notify_cb` extracts the beat period: prefer the newest **RR interval** (units of
   1/1024 s, highest index = newest, converted to ms and clamped 250–2000 ms); fall back to
   `60000/hr_value`. Disconnect restarts scanning.

2. **Pulse engine (main loop, ~120 fps via `k_msleep(8)`).** A free-running `phase` advances
   by `dt` each frame; at each beat boundary (`phase >= period`) it adopts the latest
   `target_period_ms`. `envelope(t)` is a lub-dub double-pulse built from `alpha_pulse`
   (rapid rise, soft decay, peak at `dt=tau`) — this is the visual heartbeat shape and must
   stay identical regardless of output stage. On data dropout (>5 s, `DATA_TIMEOUT_MS`) it
   falls back to a slow life-sign blink.

The current output stage is the **onboard red LED** (v0.1, threshold blink). The pending work
(see HEARTBEAT_CONTEXT.md "AUFGABE") is to swap only the output stage to drive the SK6812
strip per-pixel with the envelope as brightness — BLE/HRS/pulse logic stays untouched.

## Firmware gotchas

- **Data pin is fixed to D0 / P0.02.** The on-board AHCT level-shifter lifts 3.3 V → 5 V; LEDs
  run on 5 V. When adding the strip, use a **SPI (SPIM)-based** ws2812 driver via an
  `app.overlay` devicetree overlay (most reliable for WS2812-class timing on nRF52840).
- **SK6812 is GRB order** — wrong order makes "red" come out green.
- It is one continuous strand U1→U34; strip index `i` (0-based) = `U(i+1)`. Grid coordinates
  per index (for any radial-gradient work) are tabulated in HEARTBEAT_CONTEXT.md; center is
  cell (4,3) = U22.
- Keep a **brightness cap** in code as a safety net (red-only peak ~0.6 A is fine for the
  powerbank, but cap regardless).
- `CONFIG_FPU=y` is required (the pulse engine uses `expf`/floats). If `expf`/math fails to
  link, enable `CONFIG_NEWLIB_LIBC=y` (commented placeholder in [prj.conf](prj.conf)).
- Adding the strip means enabling `CONFIG_LED_STRIP` + the ws2812 driver in prj.conf.

## Polar H10 pairing

Open standard HRS, no bonding. Moisten the electrodes and **close the Polar phone app** —
the H10 allows only one connection at a time.

## Language note

Code comments, logs, and project docs are in German; match that style when editing.
