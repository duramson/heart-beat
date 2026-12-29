# Hardware — Heart.beat PCB v0.1

Manufacturing files for the board shown in the main [README](../README.md):
a 100 × 100 mm, 2-layer PCB (5 mm corner radius, four M3 mounting holes) with
34 SK6812 LEDs on the front and the XIAO module on the back.

<p align="center">
  <img src="heartbeat-v0.1-3d.png" width="70%" alt="3D render of the populated LED side"/>
</p>

| LED side | Back side |
|---|---|
| ![Top layer](heartbeat-v0.1-top.png) | ![Bottom layer](heartbeat-v0.1-bottom.png) |

Exported from **EasyEDA Pro v4.1.148** on 2026-12-29.

## Files

| File | What it is |
|---|---|
| [`heartbeat-v0.1-gerber.zip`](heartbeat-v0.1-gerber.zip) | Gerber + drill files (RS-274X / Excellon) — upload as-is to a PCB fab |
| [`heartbeat-v0.1-bom.csv`](heartbeat-v0.1-bom.csv) | Bill of materials with LCSC part numbers (tab-separated, UTF-16 — the format EasyEDA exports and JLCPCB accepts) |
| [`heartbeat-v0.1-pick-and-place.xlsx`](heartbeat-v0.1-pick-and-place.xlsx) | Component placement list for SMT assembly |

The files are the unmodified EDA export, only renamed. The gerber archive
holds top/bottom copper, solder mask, paste and silkscreen, the board outline,
three drill files (plated, non-plated, vias) and a flying-probe netlist.

**Not included:** the schematic and the editable EasyEDA project.

## Bill of materials

| Qty | Part | Designators | Footprint | Manufacturer part | LCSC |
|---:|---|---|---|---|---|
| 34 | SK6812 RGB LED | U1–U34 | 5050 | SK6812 | C5378720 |
| 10 | 100 nF capacitor | C1–C10 | 0603 | CL10B104KB8NNNC | C1591 |
| 2 | 100 µF capacitor | C11, C12 | 1206 | TCC1206X5R107M6R3HT | C380356 |
| 1 | 330 Ω resistor | R1 | 0603 | FRC0603J331 TS | C2907152 |
| 1 | SN74AHCT1G125 level shifter | U36 | SOT-23-5 | SN74AHCT1G125DBVR (UMW) | C20617903 |
| 1 | Seeed XIAO module | U35 | XIAO, 14 pads | — | — |

## Notes

- **XIAO module (U35):** sits on the **back** of the board and has no supplier
  part number, so an assembly service will skip it — solder it on yourself.
  The footprint is named `XIAO_NRF52840`; the XIAO boards share one 14-pad
  outline, which is why the same PCB carries the XIAO ESP32-C6 (active
  firmware) as well as the XIAO nRF52840 Sense.
- **Data path:** XIAO D0 → U36 (3.3 V → 5 V, OE# tied to GND) → R1 (330 Ω,
  placed next to the first LED) → DIN of U1.
- **LED order:** U1 is the top-right LED seen from the LED side. Every row
  runs right to left and the next row starts again on the right — a
  progressive scan, not a snake. The geometry tables in
  [`heart_core.c`](../firmware-c6/main/heart_core.c) already account for this.
- **Antenna keepout:** both copper layers are cleared under the XIAO antenna.
- **Power:** there is no separate power connector — the whole board is fed
  through the XIAO's USB-C port (its 5 V pin drives the +5V net). Keep the
  firmware brightness cap (`MAX_BRIGHT`): 34 LEDs at full white would draw
  far more than that path should carry.
