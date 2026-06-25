# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

`Heart.beat();` — a festival wearable: a **34-LED pixel heart** (SK6812) that lights in
the wearer's **real pulse rhythm**. Heart rate arrives over BLE from any standard
Heart Rate Service strap (Polar H10 etc.). 15 effect modes (single beat, lub-dub,
ripple, rainbow, plasma, Zelda half-heart, …) plus connection-status animations.

**Active platform: Seeed XIAO ESP32-C6 / ESP-IDF / NimBLE** in [`firmware-c6/`](firmware-c6/).
The repo root holds the **legacy nRF52840/Zephyr** version (`main.c`, `src/`, `prj.conf`,
`app.overlay`, [HEARTBEAT_CONTEXT.md](HEARTBEAT_CONTEXT.md)) — reference only, do not build.
A replatform back to nRF52840 Sense/Zephyr is planned (see "Portability" below).

## Build & flash (ESP-IDF)

```sh
. ~/esp/esp-idf/export.sh            # ESP-IDF v5.4 at ~/esp/esp-idf
cd firmware-c6
idf.py set-target esp32c6            # first time only
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

- C6 flashes over USB-Serial-JTAG (no UF2, no boot button). `idf.py monitor` = clean log.
- Changed `sdkconfig.defaults`? Run `rm sdkconfig && idf.py build` — defaults don't
  apply over an existing `sdkconfig`.
- If `~/esp/esp-idf` is missing submodules (NimBLE won't configure):
  `cd ~/esp/esp-idf && git submodule update --init --recursive`.
- No test suite — verification is on-device (or via a pyserial capture with an RTS reset
  pulse on the port).

## Architecture

`firmware-c6/main/` is split into a **portable core** + a thin **platform shell** + BLE:

- **`heart_core.c/.h` — portable core (framework-free).** Pulse engine
  (`alpha_pulse`/`envelope_p`), all `render_*` effects, the `modes[]` registry, geometry
  tables, color/gamma/HSV helpers, status renders (check/X/spinner/breathe), and a
  portable xorshift PRNG. Includes only `<math.h>`/`<stdint.h>`. It renders into an
  `rgb_t` framebuffer via one entry point: `heart_tick(const heart_input_t*, rgb_t[])`.
  Time and connection status come **in** through `heart_input_t`; nothing platform-specific
  is called. This is what lets ESP-IDF and (future) Zephyr share identical visuals.
- **`effects.c` — ESP-IDF platform shell.** Owns the SK6812 output (`led_strip`/RMT on
  GPIO0), the FreeRTOS `display_task`, and logging. Each frame: gather `shared_state` +
  `now_ms()` → `heart_tick()` fills the framebuffer → push to the strip. Also the
  `display_mode_*` registry forwarders the web portal calls.
- **`ble_hrs.c/.h` — NimBLE central.** Scan HRS (0x180D) → connect → sequential GATT
  discovery → subscribe; writes pulse/link status into `shared_state`. Entry:
  `ble_central_start()`.
- **`shared_state.c/.h`** — the `volatile` BLE→display bridge vars + `now_ms()`.
- **`web_portal.c/.h`** — optional WiFi SoftAP + HTTP mode picker (calls `display_set_mode`).
  Coexistence-gated, started on demand only — see [WEBINTERFACE_PLAN.md](firmware-c6/WEBINTERFACE_PLAN.md).
- **`main.c`** — `app_main` wiring only.

**Adding an effect mode:** write the `render_*` function + add one line to the
`MODE_LIST(X)` X-macro in `heart_core.c` — that single list generates both the
`pulse_mode_t` enum and the `modes[]` table. Removing a mode = delete its line.
The web portal enumerates modes from the registry automatically.

## Portability rule (keep the core clean)

`heart_core.c` must stay **framework-free** so the planned nRF52840/Zephyr port is just a
new shell. No `esp_*`/`k_*`/FreeRTOS/`led_strip`/NimBLE/logging in core; only `math.h`.
Time is always a parameter (`heart_input_t.now_ms`), never fetched in core. Use the
core's `fx_rand` (xorshift), not `esp_random`. The core writes the `rgb_t` framebuffer —
it never touches LEDs directly. Keep render math to libm functions present in both newlibs
(`expf`, `cosf`, …). Logging/timing/LED output live only in the shell.

The Zephyr port (when nRF boards arrive) reuses `heart_core.c/.h` verbatim and adds a
Zephyr shell (ws2812 output + a render task) plus its own BLE central. A formal
`core/`+`port-*/` directory split / `platform.h` is intentionally **not** built yet —
the framebuffer seam above is enough until a second platform actually exists.

## Hardware / firmware gotchas

- **WiFi↔BLE coexistence** on the C6 (one 2.4 GHz radio): with coex enabled, BLE lost
  airtime → constant `0x3e` connection drops to the strap. Fix lives in
  `sdkconfig.defaults`: `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=n`. Therefore the web portal
  is a separate "config mode" (WiFi and BLE never run together).
- **GATT discovery must be sequential** — NimBLE allows one GATT procedure per connection
  at a time. Start each stage (service → chars → descriptors → write CCCD) only from the
  previous stage's `EDONE`, or discovery never completes.
- **LED layout is a progressive L→R scan** (each row restarts at the left), NOT a snake.
  The `cell_col`/`cell_row` tables in `heart_core.c` are authoritative; the snake table in
  the legacy `HEARTBEAT_CONTEXT.md` is wrong.
- **SK6812 is GRB** (`LED_PIXEL_FORMAT_GRB`). The installed `espressif/led_strip` (2.5.5,
  pinned in `dependencies.lock`) uses `led_pixel_format`, not the newer
  `color_component_format`.
- Data pin is **D0 = GPIO0** → 330 Ω → AHCT1G125 level-shifter (3.3 V→5 V) → first DIN.
  LEDs run on 5 V; keep the brightness cap (`MAX_BRIGHT`) as a current safety net.
- Standard HRS, no bonding → **any** cheap BLE HR strap works (not Polar-only). The strap
  MAC is currently locked in `ble_hrs.c` to avoid grabbing strangers' straps at a festival.

## Language note

Code comments, logs, and docs are in German; match that style when editing.
