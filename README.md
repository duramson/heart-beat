# Heart.beat();

**A festival wearable: a 34-LED pixel heart that beats in your real pulse.**

Heart rate arrives over BLE from any standard heart-rate chest strap
(Polar H10, CooSpo, Magene, …). A custom 100×100 mm PCB with 34 SK6812 LEDs,
worn under a light t-shirt, renders each heartbeat as a soft *lub-dub* —
or as one of 14 effect modes, from subtle to full festival mode.

<p align="center">
  <img src="docs/img/heart-shirt-ripple.gif" width="420" alt="Heart.beat glowing through a white t-shirt in ripple mode"/>
  <br/>
  <em>Ripple mode, seen through a white t-shirt.</em>
</p>

> **Status:** working on the Seeed XIAO ESP32-C6 (ESP-IDF / NimBLE) —
> [`firmware-c6/`](firmware-c6/) is the active firmware. A second port to the
> XIAO nRF52840 Sense (Zephyr) is in progress in [`firmware-nrf/`](firmware-nrf/).

## How it works

```
[chest strap]  --BLE HRS-->  [XIAO ESP32-C6]  --SK6812/RMT-->  [34-LED pixel heart]
 Polar H10 etc.               NimBLE central                     custom PCB, 5 V
```

The firmware is a BLE **central**: it scans for the standard Heart Rate Service
(0x180D), connects, subscribes to notifications, and uses the **RR intervals**
(1/1024 s resolution) for beat-accurate timing — not just the averaged BPM.
A free-running pulse engine keeps phase continuity and picks up the newest beat
period at each beat boundary, so the animation never stutters when data arrives.

The beat envelope is an alpha function, `x·e^(1−x)` — a fast attack with a
natural decay, plus an optional second bump for the classic *lub-dub*.

## Features

- **Your real pulse as the clock** — RR-interval-accurate beat timing from any
  standard BLE HRS strap (no vendor lock-in).
- **14 effect modes** — single beat, lub-dub, ripple, fill, ring, rainbow,
  plasma, concentric rings, "freaky" acid ripple, comet, fire, techno strobe —
  plus two motion-driven ones on boards with an IMU: *liquid* (the fill sloshes
  towards real gravity) and *sparkle* (shaking charges up glitter). All pulse
  with the heart. Modes live in a single X-macro registry — adding one is a
  render function plus one line.
- **Connection-status choreography** — animated green check on connect, red X
  on disconnect, yellow searching spinner, and a calm red "breathing" idle so
  the heart looks alive even without a strap.
- **Web portal (opt-in)** — WiFi SoftAP with a phone-friendly mode picker
  (WiFi/BLE coexistence is the tricky part — see notes below).
- Gamma correction, brightness cap as a current safety net, radial gradient
  from the heart's center.

## Hardware

| Part | Choice |
|---|---|
| MCU | Seeed XIAO ESP32-C6 (BLE + WiFi) |
| LEDs | 34× SK6812 5050 (WS2812 protocol, **GRB**), 12 mm pitch pixel heart |
| Level shifter | SN74AHCT1G125 (3.3 V → 5 V), OE# tied to GND |
| Data path | D0 = GPIO0 → AHCT1G125 → 330 Ω → first DIN |
| Power | 5 V from a USB-C power bank; 100 nF per 4 LEDs + bulk MLCC |
| Board | Custom 100×100 mm PCB, magnet mount, copper keepout under the antenna |

<p align="center">
  <img src="docs/img/pcb-lit.jpg" height="300" alt="The bare Heart.beat PCB with all 34 LEDs lit"/>
  <img src="docs/img/pcb-lubdub.gif" height="300" alt="The bare PCB pulsing in lub-dub mode"/>
  <br/>
  <em>The bare board (v0.1) — static, and beating in lub-dub mode.</em>
</p>

<p align="center">
  <img src="hardware/heartbeat-v0.1-top.png" width="48%" alt="PCB layout, LED side: 34 SK6812 in the heart pattern, level shifter bottom left"/>
  <img src="hardware/heartbeat-v0.1-bottom.png" width="48%" alt="PCB layout, back side: XIAO footprint bottom right"/>
  <br/>
  <em>Layout: LED side (left) and back side with the XIAO footprint (right).</em>
</p>

The manufacturing files — **gerbers, BOM and pick-and-place list** — are in
[`hardware/`](hardware/), ready to upload to a PCB fab. The schematic and the
editable EDA project are not included.

The LED chain is a **progressive scan** — every row runs in the same direction
and the next row starts again on the same side (not a snake). Seen from the LED
side, the first LED is top right. The geometry tables in
[`heart_core.c`](firmware-c6/main/heart_core.c) are the single source of truth.

## Firmware architecture

The code is split into a **portable, framework-free core** and thin
**platform shells** — the reason the visuals are pixel-identical across MCUs:

```
firmware-c6/main/
  heart_core.c/.h   portable core: pulse engine, all render_* effects, mode
                    registry (X-macro), geometry, gamma/HSV, status renders.
                    Only <math.h> — no ESP-IDF, no RTOS, no logging.
                    One entry point: heart_tick(input) -> rgb framebuffer
  effects.c         ESP-IDF shell: SK6812 via RMT (led_strip), display task
  ble_hrs.c         NimBLE central: scan -> connect -> GATT discovery -> notify
  web_portal.c      optional SoftAP + HTTP mode picker
  shared_state.c    volatile BLE -> display bridge
  main.c            wiring only

firmware-nrf/       Zephyr shell for the XIAO nRF52840 Sense (work in progress)
                    — compiles the same heart_core.c verbatim, adds ws2812-SPI
                    output, Zephyr BLE central and IMU double-tap mode switching
legacy/             first nRF52840 firmware generation (reference only)
docs/               engineering notes (incl. the nRF52840 bring-up saga)
```

Time and connection state flow **into** the core through `heart_input_t`;
the core renders into an `rgb_t[34]` framebuffer and never touches hardware.

## Build & flash (ESP32-C6)

Requires [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) v5.1+ (tested
with v5.4):

```sh
. ~/esp/esp-idf/export.sh
cd firmware-c6
idf.py set-target esp32c6          # first time only
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

The C6 flashes over USB-Serial-JTAG — no boot button, no UF2. `idf.py monitor`
shows the log (`HR … bpm`).

**Note:** out of the box the firmware connects to the first HRS strap it
finds. At a festival that may be a stranger's — to lock it onto your own
strap, copy
[`strap_mac.example.h`](firmware-c6/main/strap_mac.example.h) to `strap_mac.h`
(git-ignored), enter your strap's MAC and do a full rebuild. The same file
is used by both firmware ports.

### nRF52840 port

The Zephyr port (upstream Zephyr 4.4.1, board `xiao_ble/nrf52840`) runs the
shared core on the XIAO nRF52840 Sense, with its own BLE central, double-tap
mode switching and the IMU-driven effects; the IMU axis mapping is still
being tuned on the assembled pendant. Flashing UF2 from modern macOS is its
own adventure —
documented in [`docs/NRF_BRINGUP.md`](docs/NRF_BRINGUP.md), including a
readback-verify script that ended a two-toolchain ghost hunt.

## Development notes (hard-won)

- **WiFi ↔ BLE coexistence (ESP32-C6):** one 2.4 GHz radio for both. With WiFi
  active alongside BLE, the strap connection suffered constant `0x3e` drops.
  The web portal is therefore strictly on-demand; the safest configuration
  keeps WiFi off during normal pulse operation.
- **NimBLE GATT discovery must be sequential** — one procedure per connection.
  Start each stage (service → characteristics → descriptors → CCCD write) only
  from the previous stage's `EDONE`, or discovery silently never completes.
- **SK6812 is GRB.** If red comes out green, it's this.
- **Any strap works:** standard HRS, no bonding — a cheap strap plus the heart
  makes a nice gift set.

## License

[MIT](LICENSE) — with one exception:
[`firmware-nrf/src/ble_hrs.c`](firmware-nrf/src/ble_hrs.c) contains scaffolding
derived from the Zephyr `central_hr` sample (© Intel Corporation) and is
covered by [Apache-2.0](LICENSES/Apache-2.0.txt); see the notice in that file.
