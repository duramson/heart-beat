# Heart.beat(); — Projekt-Kontext & Handoff

Wearable für Festivals: ein **rotes Pixel-Herz aus LEDs** auf einer PCB, getragen
unter einem hellen T-Shirt, das im **echten Puls-Takt** des Trägers blinkt
(Lub-dub-Animation). Herzdaten kommen per BLE von einem **Polar H10**.

Die Platine ist **fertig gefertigt und liegt vor**. MCU ist programmiert/testbar.
**Diese Session soll die finale Strip-Firmware schreiben** (siehe „Aufgabe").

---

## Hardware (final, wie gebaut)

| Teil | Wahl | Hinweise |
|---|---|---|
| MCU | Seeed **XIAO nRF52840** (non-Sense) | Zephyr-Board `xiao_ble` |
| LEDs | **34× SK6812** 5050 (LCSC C5378720) | adressierbar, WS2812-Protokoll, **GRB**-Reihenfolge |
| Level-Shifter | SN74AHCT1G125 SOT-23-5 (UMW C20617903) | 3,3 V → 5 V, OE# fest auf GND |
| Serienwiderstand | 330 Ω | vor dem ersten DIN |
| Decoupling | 9× 100 nF (1 pro 4 LEDs) | + Bulk 2× 47–100 µF MLCC (1210) am 5-V-Eingang |
| Strom | USB-C-**Powerbank** → XIAO-USB-C | 5-V-Pin speist LED-Rail mit |

**Mechanik:** rechteckige 100×100-mm-Platine, einseitig bestückt (Oberseite),
Eckbohrungen, Befestigung per Magnete + 3D-Rückplatte, Rückseite conformal-coated,
Kupfer-Keepout über der XIAO-Keramikantenne.

### Signalkette / Pinout
```
XIAO GPIO D0 (P0.02) ──► 330Ω ──► AHCT1G125 (A→Y, OE#=GND, VCC=5V) ──► U1 DIN
5V (Powerbank via XIAO 5V-Pin) ──► LED-Rail (Top-Pour) + Shifter VCC
GND gemeinsam (Bottom-Plane), GND-Vias pro LED
```
- **Datenpin = D0 = P0.02.**
- LED-Versorgung **5 V** (nicht 3V3); Datenpegel wird über den AHCT auf 5 V geliftet.

---

## Herz-Geometrie (für radialen Gradient)

Gefülltes Pixel-Herz, **12 mm Pitch**, zentriert auf der 100×100-Platine.
Mittelzelle = **U22** = Board-Mitte. Physische Position einer Zelle:
`x = 50 + (col−4)·12 mm`, `y = 50 + (row−3)·12 mm`.

Die **Datenkette** läuft als Snake U1→U34; **Strip-Index `i` (0-based) = U(i+1)**.
Grid-Koordinaten (col,row) je Strip-Index — für Abstand-zur-Mitte-Gewichtung:

```
idx U   col,row      idx U   col,row      idx U   col,row
 0  U1   (2,0)        12 U13  (2,2)        24 U25  (1,3)
 1  U2   (3,0)        13 U14  (3,2)        25 U26  (2,4)
 2  U3   (5,0)        14 U15  (4,2)        26 U27  (3,4)
 3  U4   (6,0)        15 U16  (5,2)        27 U28  (4,4)
 4  U5   (7,1)        16 U17  (6,2)        28 U29  (5,4)
 5  U6   (6,1)        17 U18  (7,2)        29 U30  (6,4)
 6  U7   (5,1)        18 U19  (7,3)        30 U31  (5,5)
 7  U8   (4,1)        19 U20  (6,3)        31 U32  (4,5)
 8  U9   (3,1)        20 U21  (5,3)        32 U33  (3,5)
 9  U10  (2,1)        21 U22  (4,3)*center 33 U34  (4,6)
10  U11  (1,1)        22 U23  (3,3)
11  U12  (1,2)        23 U24  (2,3)
```
Bitmap-Form:
```
. . # # . # # . .
. # # # # # # # .
. # # # # # # # .
. # # # # # # # .
. . # # # # # . .
. . . # # # . . .
. . . . # . . . .
```

---

## Strombudget

Rot-only, 34 LEDs: Peak ~0,6 A, Puls-Schnitt ~0,2–0,3 A bei 5 V. Powerbank trägt
das mühelos. 5 V ist stabil → Helligkeit kann hoch gefahren werden (Stoff schluckt
Licht). Trotzdem eine **Helligkeitsobergrenze** im Code als Sicherheitsnetz.

---

## Firmware-Stand

**Stack: nRF Connect SDK / Zephyr**, Board `xiao_ble`. Build per
`west build -b xiao_ble`; Flash per UF2 (2× Reset → `XIAO-BOOT` → `zephyr.uf2`
draufkopieren) oder SWD.

**v0.1 existiert und ist getestet** (trieb die rote Onboard-LED als Lub-dub-Blink,
um BLE + RR + Timing zu verifizieren). Bewährte Bausteine:

- **BLE Central:** `bt_scan` (Filter auf HRS-UUID `BT_UUID_HRS`, `connect_if_match=1`)
  → `bt_gatt_dm` Discovery → `bt_hrs_client` → `bt_hrs_client_measurement_subscribe`.
- **Notify-Callback** liefert `meas->hr_value` (bpm) und, wenn
  `meas->flags.rr_intervals_present`, die **RR-Intervalle** `meas->rr_intervals[]`
  (Einheit **1/1024 s**, Index 0 = älter, höchster Index = neuestes). Periode:
  `rr_ms = rr * 1000 / 1024`. Sanity-Clamp 250–2000 ms.
- **Pulse-Engine (free-running):** Phase läuft mit `dt` weiter; am Schlag-Anfang
  (`phase >= period`) wird die neueste RR-Periode übernommen. Hüllkurve:
  - `alpha_pulse(dt, tau) = (dt/tau) * exp(1 - dt/tau)`  (Peak bei dt=tau)
  - `envelope(t) = BASELINE + 1.0*alpha_pulse(t, LUB_TAU) + DUB_AMP*alpha_pulse(t-DUB_OFFSET, DUB_TAU)`, geклippt auf 1.0
  - Parameter: `LUB_TAU=55, DUB_OFFSET=210, DUB_TAU=45, DUB_AMP=0.5, BASELINE=0.04` (ms)
- **Loop** ~120 fps (`k_msleep(8)`). Bei Dropout (>5 s keine Daten) Fallback-Animation.

prj.conf-Kern: `CONFIG_BT, BT_CENTRAL, BT_GATT_CLIENT, BT_GATT_DM, BT_SCAN,
BT_SCAN_FILTER_ENABLE, BT_SCAN_UUID_CNT=1, BT_HRS_CLIENT,
BT_HRS_CLIENT_RR_INTERVALS_COUNT=10, FPU=y, LOG=y`.
(Falls `expf` nicht linkt: `CONFIG_NEWLIB_LIBC=y`.)

**Pairing:** H10 = offener Standard-HRS, kein Bonding. Elektroden anfeuchten;
Polar-App am Handy schließen (H10 erlaubt nur 1 Verbindung).

---

## AUFGABE für diese Session

Die **Ausgabestufe** von der Onboard-LED auf den **SK6812-Strang** umstellen,
BLE/HRS/Pulse-Logik unverändert übernehmen. Konkret:

1. **Devicetree-Overlay**: WS2812-kompatibler `led_strip` über **SPI (SPIM)** auf
   **D0 (P0.02)**, 34 LEDs, **GRB**, korrektes one/zero-Timing für SK6812 auf nRF52840.
   (SPI-basierter ws2812-Treiber ist auf nRF am zuverlässigsten.)
2. **Per-Pixel-Rendering**: `envelope(phase)` treibt die **rote** Helligkeit. Optional
   **radialer Gradient**: pro Strip-Index Helligkeit × Falloff nach Abstand der
   (col,row)-Zelle zur Mitte (4,3) → Puls „atmet" vom Kern nach außen.
3. **Gamma-Korrektur** (~2.2–2.4) für weiche Fades; **Helligkeitsobergrenze**.
4. **Dropout-Fallback**: jetzt mit Helligkeit → sanftes Breathing statt Blinken.
5. prj.conf um `CONFIG_LED_STRIP` + ws2812-Treiber ergänzen.

### Constraints / Gotchas
- SK6812 = **GRB** (sonst „rot kommt grün raus").
- Datenpin fix **P0.02 / D0**; Pegel-Lift macht der AHCT auf der Platine.
- LED-Versorgung **5 V**.
- NCS-Ziel ~2.5–2.7 (APIs `bt_hrs_client`/`bt_scan`/`bt_gatt_dm` dort stabil).
- Strom rot-only ~0,6 A Peak — Helligkeit darf hoch, Cap als Schutz.
- Es ist genau **ein durchgehender Strang** (U1→U34), kein Multi-Segment.

### Projektstruktur (Zephyr-App)
```
heartbeat/
  CMakeLists.txt
  prj.conf
  app.overlay        <- NEU: ws2812 led_strip
  src/main.c
```
