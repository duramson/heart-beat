# nRF52840 Bring-up — Stand, Saga & Flash-Pipeline

## ✅ GELÖST (2026-07-02, macOS): heart_core läuft auf dem nRF52840 Sense

**`build-full` (upstream Zephyr 4.4.1) bootet und läuft auf dem frischen XIAO
nRF52840 Sense** (3×-Blink + 2-Hz-Statustakt). Es waren ZWEI überlagerte Fehler,
die sich gegenseitig maskiert haben:

1. **Der macOS-Flash-Pfad hat größere Images nie abgeliefert.** Der fskit-Bug
   betrifft nur xattr-Kopien (`cp`, Finder, `ditto`) — **plain `O_WRONLY`-Writes
   mit `fsync` gehen durch**, ohne sudo, ohne Legacy-Mount:
   `scripts/flash-macos-uf2write.py` (DER neue Flash-Weg; wartet auch aufs
   Reboot-Signal). Der Legacy-Mount-`cp` hat bei 260-Block-Images den Bootloader
   nie zum Übernehmen gebracht (Volume blieb gemountet = nichts geflasht) —
   dadurch lief bei allen „Crash"-Beobachtungen in Wahrheit das ALTE Image.
   Beweis: `scripts/readback-verify.sh` (liest `CURRENT.UF2` vom Bootloader
   zurück, byteweiser Vergleich — erst „altes Windows-Image", nach
   python-Write „IDENTISCH").
2. **Das alte non-Sense-Board bootet auch byteverifizierte Images nicht**
   (build-full und build-diag: Flash nachweislich korrekt, LED komplett tot,
   Crash vor `SYS_INIT(EARLY)`; auch upstream-blinky dunkel). Auffällig:
   `INFO_UF2.TXT` meldet dort **„SoftDevice: not found"** (Sense: S140 7.3.0
   intakt) — das Board ist hardware-/flashseitig verdächtig. Bare-Metal-Test
   (72-Byte-Blinky, scratchpad) stand noch aus, als es entnervt abgezogen wurde.

**Konsequenz für die alten Bisektions-Ergebnisse: ALLE Datenpunkte von vor dem
Readback-Verify sind ungültig** (unbekannt, was wirklich im Flash lag). Die
„CONFIG_FPU=y crasht"- und „heart_core-Link crasht"-Thesen unten sind damit
unbelegt und müssen bei Bedarf auf dem Sense neu getestet werden (FPU=y wäre
für die Puls-Mathe ein Tempo-Gewinn).

**Nächste Schritte:** PCB ans Sense löten → No-Link-Choreografie prüfen
(Spinner → 3× X → Atmen) → BLE-HRS-Client als Zephyr-Schale nachziehen →
`CONFIG_FPU=y` neu testen.

### Neues Build-Env (macOS, nativ — ersetzt das NCS-Gefrickel)

- Upstream **Zephyr v4.4.1** + **Zephyr-SDK 1.0.1** in `~/zephyrproject`
  (west-Workspace, venv: `source ~/zephyrproject/.venv/bin/activate`).
- Bauen: `cd ~/zephyrproject && west build -p always -b xiao_ble/nrf52840 \
  <repo>/firmware-nrf -d <repo>/firmware-nrf/build-full`
- Flashen: RST doppelt → `python3 firmware-nrf/scripts/flash-macos-uf2write.py
  firmware-nrf/build-full/zephyr/zephyr.uf2` (kein sudo!)
- Verifizieren (bei Zweifeln): erneut RST doppelt →
  `bash firmware-nrf/scripts/readback-verify.sh <geflashtes.uf2>`
- Diagnose-Builds: `-- -DCONFIG_COMPILER_OPT='"-DHEART_DIAG"'` (Early-Marker +
  Stage-Blinkcodes) bzw. `'"-DHEART_LINK_ONLY"'` (Kern gelinkt, nie gerufen).

## TL;DR Stand (2026-07-02, macOS, VORMITTAG) — dritte Toolchain + Readback-Plan (historisch)

Neues, natives macOS-Build-Env (dritter unabhängiger Datenpunkt neben macOS-NCS
und Windows-NCS): **upstream Zephyr v4.4.1 + Zephyr-SDK 1.0.1** in
`~/zephyrproject` (venv: `source ~/zephyrproject/.venv/bin/activate`, dann
`west build -b xiao_ble/nrf52840 firmware-nrf -d firmware-nrf/build-<x>`).
Auch eine **andere Kernel-Version** als NCS v3.2.4 — falls der Bug dort lag,
läuft dieses Image einfach.

**Wichtige Re-Interpretation der Windows-Findings:** Der Diagnose-Build
enumerierte kurz als **VID 2FE3 — das ist Zephyrs USB-VID**, nicht der
Adafruit-Bootloader (239A). Heißt: Kernel + Treiber-Init liefen bereits!
„Crash vor main()" ist damit wackelig. Und: der gemeinsame Faktor von macOS-
und Windows-Fehlschlag ist nicht nur die Toolchain-Familie, sondern auch der
**Bootloader-0.6.1-MSC-Schreibpfad** — These „Bootloader korrumpiert größere
Images beim Schreiben" ist NICHT widerlegt und jetzt direkt testbar:
`scripts/readback-verify.sh` liest `CURRENT.UF2` (live vom Bootloader
generierter Flash-Inhalt) zurück und vergleicht byteweise. Kein SWD nötig.

Build-Matrix liegt gebaut vor (alle UF2s strukturell verifiziert: lückenlos,
Family 0xADA52840, App @ 0x27000, Vektortabellen plausibel):

| Build | Inhalt | Beantwortet |
|---|---|---|
| `build-full` | Voll-Firmware, FPU=n | Läuft's mit Zephyr 4.4.1 einfach? |
| `build-diag` | + `-DHEART_DIAG` | SYS_INIT(EARLY)-LED-Marker (4 Flicker, roh via P0-Register) + Stage-Blinken im Fatal-Handler |
| `build-linkonly` | heart_core gelinkt, NIE aufgerufen (`-DHEART_LINK_ONLY`) | Link-Effekt vs. Laufzeit-Effekt (offene Blind-Achse) |
| `build-fpu-diag` | FPU=y + Diagnose | FPU-Achse; Early-Marker zeigt, ob prep_c (inkl. FPU-Init) überlebt |

Flash-Reihenfolge: full → (falls dunkel) diag → readback-verify → linkonly.


Wiederbelebung des Zephyr-Ports (XIAO **nRF52840**, non-Sense, auf der Herz-PCB) als
zweite Schale um den portablen `heart_core.c`. Der C6/ESP-IDF-Build (`firmware-c6/`)
bleibt das laufende Produktiv-System; dies hier ist der Port-Versuch.

## TL;DR Stand (2026-07-01, Windows) — env-These WIDERLEGT

Neu aufgesetzt unter **Windows** (nRF Connect SDK v3.2.4 via `nrfutil sdk-manager`
nach `C:\ncs`; Env-Script `~/nrf-tools/ncs-env.ps1`; Flash per `~/nrf-tools/flash-uf2.ps1`,
UF2-Drag-Drop funktioniert nativ). Bisektion mit verlässlicher Onboard-LED:

- ❌ **„Kaputtes macOS-Build-Env" ist WIDERLEGT** — die frische Windows-Toolchain
  erzeugt **exakt denselben Fehler**. Die Ursache ist nicht das Env.
- ✅ **Flash/Boot/LED-Kette gesund**: Zephyr-`blinky` (FPU=n) blinkt sauber.
- ❌ **ws2812-SPI-Treiber ausgeschlossen**: Build mit `CONFIG_SPI/LED_STRIP/
  WS2812_STRIP_SPI=n` + `USE_STRIP=0` bootet **trotzdem nicht**.
- ✅ **Fehler hängt am Linken von `heart_core`** und der Fault ist **prä-GPIO-früh**:
  weder eine USB-CDC-Konsole (Snippet `cdc-acm-console`, USB enumeriert kurz als
  VID_2FE3, dann Halt) **noch** ein eigener `k_sys_fatal_error_handler` (blinkt die
  Onboard-LED) geben **irgendetwas** aus.
- `heart_core.c` ist strukturell sauber (nur `math.h`/`stddef.h`, alle Globals BSS/
  `const`, **kein** `__attribute__((constructor))`/`SYS_INIT`) → per Standard-C
  unmöglich Pre-main-Fault → riecht nach **Toolchain-/Link-/Startup-Interaktion**.

**🔴 Konsequenz: ohne Onboard-Debugger ist Weiterraten sinnlos.** Nächster Schritt:
**SWD-Probe** (2. RPi Pico als CMSIS-DAP/picoprobe, oder J-Link) → RTT+GDB →
Fault-PC + CFSR direkt lesen. Noch offene Blind-Achsen: `CONFIG_FPU=y`; `heart_core`
linken aber **nicht** aufrufen (Link- vs. Laufzeit-Fault trennen).

Diagnose-Gerüst steckt (guarded) in `src/main.c` — Build mit `-DHEART_DIAG`
(Stage-Marker + LED-Fatal-Handler).

## TL;DR Stand (2026-06-25) — historisch (env-These, inzwischen widerlegt)

- ✅ **`heart_core.c` baut wortgleich auf Zephyr** (`firmware-nrf/`, single source aus `firmware-c6/main`).
- ✅ **Flashen auf macOS 26 GELÖST** (war wochenlang der Killer): nativer Drag-Drop/`cp`
  ist durch den **fskit**-Bug tot, Serial-DFU schreibt **tote** Images. Funktioniert hat
  nur der **Legacy-msdos-Mount** (siehe unten). `blinky` lief darüber nachweislich.
- 🔴 **OFFENER BLOCKER**: Sobald etwas Nicht-Triviales dazukommt, **crasht die Firmware
  VOR `main()`**. Per Bisektion (zuverlässiger Flash + Onboard-LED als Signal):
  - bare blink, `CONFIG_FPU=n` → **LED lebt** ✅
  - bare blink + **`CONFIG_FPU=y`** → **dunkel** (Crash vor main)
  - heart_core gelinkt+aufgerufen, `CONFIG_FPU=n` → **dunkel** (Crash vor main)
  → **`CONFIG_FPU=y` UND `heart_core`-Link killen den Boot je für sich.** Das riecht stark
  nach **kaputtem/mismatchtem Build-Env** (unser handgeflicktes macOS-NCS), nicht nach Code
  (heart_core ist framework-frei, ohne Boot-Hooks — dürfte gar nicht vor main faulten).
- ⏭️ **Plan: morgen unter Windows neu bauen + flashen.** Windows hat den fskit-Bug nicht
  (UF2-Drag-Drop funktioniert nativ) **und** ein frischer Toolchain-Build testet zugleich
  die „kaputtes Env"-These. `prj.conf` steht aktuell auf **Soft-Float** (`CONFIG_FPU=n`) —
  bootet das unter Windows mit `CONFIG_FPU=y`, war's das macOS-Env.

## ⚠️ macOS 26 + fskit: Flashen ist die Hölle (auf Windows irrelevant)

macOS 26.5.1 nutzt den **fskit**-msdos-Treiber. Schreiben aufs UF2-Bootloader-Laufwerk
schlägt **komplett** fehl — `cp`, `cp -X`, `ditto`, Finder, **sogar als root**:
`could not copy extended attributes … Device not configured`.
**Serial-DFU** (`adafruit-nrfutil dfu serial`) meldet „Device programmed", aber die App
**läuft nie** (egal ob `--singlebank` oder Dual-Bank). **Nicht benutzen.**

### Funktionierender macOS-Flash: Legacy-msdos-Mount

`firmware-nrf/scripts/flash-macos-legacy-mount.sh` — hängt das fskit-Volume aus, mountet
mit dem **alten Kernel-msdos-Treiber** neu (`/sbin/mount_msdos` → lädt `msdosfs.kext`),
dann nativer `cp -X`. Mount-Flags zeigen dann `(msdos, local, noowners)` **ohne fskit**,
voller Write, Drive ejected, Board rebootet. **Bewiesen: so geflashtes `blinky` läuft.**

```sh
# Board in den Bootloader: RST DOPPELT tippen -> XIAO-SENSE mountet
#   (Bootloader 0.6.1: KEINE atmende LED; der Mount IST das einzige Signal.
#    Board-ID sagt "Sense", obwohl Silizium non-Sense -> kosmetisch.)
sudo bash firmware-nrf/scripts/flash-macos-legacy-mount.sh <pfad/zur.uf2>
```

Alternative `flash-macos-dd.sh` (Raw-`dd` auf `/dev/rdiskN`): funktioniert für winzige
Images (blinky), ist für größere aber unzuverlässig → Legacy-Mount bevorzugen.

## ✅ Empfohlener Weg ab morgen: Windows (oder Linux/Container)

Auf Windows gibt es keinen fskit-Bug — der **Standard-UF2-Weg** funktioniert:
1. nRF Connect SDK für Windows (Toolchain Manager) **oder** Zephyr-Docker-Container
   (wie `github.com/tonilekic/2dof-tilt-platform-fw`: upstream Zephyr + Zephyr-SDK im Container).
2. `west build -b xiao_ble/nrf52840 firmware-nrf`
3. RST doppelt tippen → Laufwerk mountet → `build/zephyr/zephyr.uf2` **draufziehen**
   → Board rebootet in die App. Fertig (one-shot, wie beim C6).
4. **FPU-Gegentest:** Wenn der Boot läuft, in `prj.conf` `CONFIG_FPU=y` setzen und neu
   flashen. Bootet es weiterhin → es war das macOS-Build-Env. Crasht es → echter
   FPU-Init-Bug (dann `CONFIG_FPU_SHARING=n` probieren, sonst Soft-Float behalten).

## Onboard-LED als Status-Kanal (kein USB-CDC nötig)

`led0 = P0.26` (rote User-LED, `GPIO_ACTIVE_LOW`). `src/main.c` nutzt sie als Selbstdiagnose:
3× Blinken = `main()` erreicht · schnelles Dauerflackern = LED-Strang nicht bereit ·
ruhiger ~2 Hz-Takt = Schleife läuft (Herz sollte leuchten) · gar nichts = Crash vor main.

## Hardware-Fakten (XIAO nRF52840)

- **Kein Onboard-Debugger** (nur SWD-Pads) — DAS ist der eigentliche Grund, warum das hier
  so zäh ist vs. C6 (der hat USB-Serial-JTAG onboard → Logs+GDB gratis). Eine SWD-Probe
  (Pi Pico picoprobe / J-Link) → RTT + GDB → Fault-Register direkt lesen, Schluss mit Raten.
  Der ebenfalls vorhandene **nRF54L15 hat einen Onboard-SAMD11-Programmer** → `west flash`/RTT
  sofort (anderer Chip, aber heart_core ist portabel).
- Adafruit-UF2-Bootloader, **App @ 0x27000** (Zephyrs `xiao_ble` setzt das korrekt; bestätigt).
  „SoftDevice: not found" ist für Zephyr normal (eigener Controller, kein S140).
- Datenpin **D0 = P0.02** → 330 Ω → AHCT1G125 (3,3→5 V) → erster DIN. SK6812 = GRB.

## Toolchain (macOS, NCS)

- nRF Connect SDK **v3.2.4**, Bundle `185bb0e3b6`, Target `xiao_ble/nrf52840` (**non-Sense!**).
- Env reconstructed in `/tmp/nrf_env.sh` (flüchtig) — `west` nicht global installiert.
  **Verdacht: genau dieses Env erzeugt die nicht-bootenden Images.** Darum: Windows/Container.

## Architektur (geteilt mit dem C6)

`heart_core.c/.h` (in `firmware-c6/main/`) ist der portable, framework-freie Kern
(Pulse-Engine, alle `render_*`-Modi, Geometrie, Farb-/Gamma-Helfer) und wird von
`firmware-nrf/CMakeLists.txt` **wortgleich** mitkompiliert. `firmware-nrf/src/main.c` ist
die dünne Zephyr-Schale (LED-Strang via ws2812-SPI + Onboard-Status-LED). BLE-HRS-Client
ist der nächste Schritt nach dem Boot-Fix.
```
firmware-nrf/
  CMakeLists.txt        <- zieht ../firmware-c6/main/heart_core.c rein
  prj.conf              <- Soft-Float-Default (siehe FPU-Hinweis)
  app.overlay           <- ws2812 led_strip auf SPIM3/P0.02
  src/main.c            <- Schale + Onboard-LED-Diagnose
  scripts/flash-macos-legacy-mount.sh   <- DER funktionierende macOS-Flash
  scripts/flash-macos-dd.sh             <- Fallback (raw dd)
```
