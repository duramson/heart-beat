# Heart.beat();

Ein Festival-Wearable: ein **34-LED Pixel-Herz**, das im **echten Puls-Rhythmus**
des Trägers leuchtet. Die Herzfrequenz kommt per BLE von einem Brustgurt
(Standard Heart Rate Service), die Animation läuft auf einem Seeed XIAO ESP32-C6.

> Status: **funktioniert** auf XIAO ESP32-C6 (ESP-IDF / NimBLE). Aktive Firmware:
> [`firmware-c6/`](firmware-c6/). Die ursprüngliche nRF52840/Zephyr-Variante im
> Repo-Root ist Legacy (siehe unten).

## Features

- **Echter Puls als Takt** — BLE-Central abonniert den Heart Rate Service (0x180D),
  nutzt die RR-Intervalle für beat-genaues Timing.
- **15 Effekt-Modi** — von dezent (einzelner Schlag, Lub-dub) über thematisch
  (Ring, Outline, Zelda-Halbherz) bis psychedelisch (Rainbow, Plasma, Spin,
  konzentrische Ringe, Techno-Strobe). Jeder pulst in der Helligkeit mit dem Herz.
- **Auto-Cycle** zum Durchprobieren (alle 30 s), später per Web-Portal wählbar
  (siehe [`firmware-c6/WEBINTERFACE_PLAN.md`](firmware-c6/WEBINTERFACE_PLAN.md)).
- **Beliebiger BLE-Pulsgurt** — Standard-HRS, kein Polar-Zwang. Günstige Gurte
  (CooSpo/Magene o. ä.) funktionieren → ideal als „Herz + Gurt"-Set.
- Gamma-Korrektur, Helligkeits-Cap, radialer Gradient ab Herzmitte.

## Hardware

| Teil | Wahl |
|---|---|
| MCU | Seeed XIAO ESP32-C6 (BLE + WiFi) |
| LEDs | 34× SK6812 (WS2812-Protokoll, GRB), Pixel-Herz, 12 mm Pitch |
| Datenpin | D0 = GPIO0 → 330 Ω → AHCT1G125 Level-Shifter (3,3 V→5 V) → DIN |
| Versorgung | 5 V (USB-C-Powerbank) |
| Platine | 100×100 mm, Magnet-Montage |

## Build & Flash

```sh
. ~/esp/esp-idf/export.sh
cd firmware-c6
idf.py set-target esp32c6      # nur beim ersten Mal
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

Der C6 flasht direkt über USB-Serial-JTAG (kein UF2, kein Bootloader-Button).
`idf.py monitor` zeigt das saubere Log (`HR … bpm`).

## Architektur

Zwei entkoppelte Hälften über `volatile`-Zustand verbunden:

1. **BLE-Central (NimBLE)** — Scan auf HRS → Connect → sequentielle GATT-Discovery
   (Service → Characteristic → CCCD) → Subscribe. RR-Intervall (1/1024 s) wird zur
   Schlagperiode; Fallback `60000/bpm`.
2. **Pulse-Engine (FreeRTOS-Task, ~120 fps)** — freilaufende Phase, übernimmt am
   Schlag-Anfang die neueste Periode; pro Modus eine `render_*`-Funktion treibt den
   SK6812-Strang via RMT (`espressif/led_strip`). Bei Dropout sanftes Breathing.

Die Herz-Hüllkurve (`alpha_pulse`/`envelope_p`) und die LED-Geometrie sind die
visuelle Signatur und bleiben über alle Ausgabestufen identisch.

## Notizen aus der Entwicklung

- **WiFi/BLE-Coexistence**: Auf dem C6 teilen sich beide eine Antenne. Aktive Coex
  schnitt BLE Funkzeit weg → ständige `0x3e`-Verbindungsabbrüche zum Gurt. Fix:
  Coex aus, BLE bekommt das Funkmodul allein. → Web-Portal daher als getrennter
  „Config-Mode" geplant (WiFi und BLE nie gleichzeitig).
- **GATT-Discovery**: NimBLE erlaubt nur **eine** Prozedur pro Verbindung — jede
  Stufe erst im `EDONE` der vorherigen starten, sonst kein Abschluss.
- **LED-Layout**: progressiver L→R-Scan pro Reihe (keine Snake).

## Repo-Layout

```
firmware-c6/        ← aktive Firmware (ESP-IDF / NimBLE)
  main/heartbeat.c
  WEBINTERFACE_PLAN.md
main.c, src/, *.conf, *.overlay   ← Legacy nRF52840/Zephyr (Referenz)
HEARTBEAT_CONTEXT.md              ← Hardware-Kontext (Achtung: Snake-Tabelle veraltet)
```
