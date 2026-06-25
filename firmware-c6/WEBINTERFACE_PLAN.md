# Heart.beat(); — Web-Interface Planung (ESP32-C6)

Ziel: ein **On-Demand-Konfigurationsportal** über WLAN, um Effekte/Parameter live
vom Handy zu tunen — ohne Neukompilieren. Modus wählen, Helligkeit, Gradient,
Auto-Cycle, H10 auswählen. Persistiert in NVS.

---

## ⚠️ Der zentrale Caveat: WLAN ↔ BLE-Coexistence

Wir haben die H10-Verbindung **nur dadurch stabil bekommen, dass wir die
Coexistence ausgeschaltet haben** (siehe `sdkconfig.defaults`):

```
CONFIG_ESP_COEX_SW_COEXIST_ENABLE=n
CONFIG_ESP_WIFI_ENABLED=n
```

Grund: Der C6 teilt sich **ein** 2,4-GHz-Funkmodul zwischen WLAN und BLE. Mit
aktiver Coexistence wurde BLE Funkzeit weggeschnitten → ständige
`0x3e`-Verbindungsabbrüche zum H10 (Connection failed to be established).

**Daraus folgt für das Webinterface:** WLAN und die BLE-Pulsverbindung gleichzeitig
dauerhaft laufen zu lassen ist riskant. Drei Strategien, von sicher nach riskant:

### Strategie A — „Config-Mode" (EMPFOHLEN, kein Coex nötig)
Das Portal ist ein **separater Betriebsmodus**, kein Dauerzustand:
1. Auslöser (siehe unten) → BLE sauber trennen/stoppen (`nimble_port_stop`/disconnect).
2. WLAN-SoftAP + HTTP-Server hochfahren, Einstellungen anzeigen/ändern.
3. „Speichern & Zurück" → Settings in NVS, **Reboot** in den normalen BLE-only-Betrieb.

→ WLAN und BLE laufen **nie gleichzeitig** → Coexistence bleibt aus, H10-Stabilität
bleibt erhalten. Während Config-Mode pulst das Herz halt nicht — für ein Tuning-Menü
völlig ok.

### Strategie B — Coex an, beide gleichzeitig (nur wenn A nicht reicht)
`CONFIG_ESP_WIFI_ENABLED=y` + `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=y`.
**Muss am echten H10 auf Stabilität getestet werden** — erwartbar wieder mehr
BLE-Dropouts, gerade im RF-Chaos eines Festivals. Nur nehmen, wenn Live-Tuning
*während* der Puls läuft zwingend gebraucht wird.

### Strategie C — WLAN nur in der Boot-Phase
SoftAP für die ersten ~30 s nach Boot (bevor/während BLE scannt), danach WLAN aus.
Kompromiss; trotzdem kurzzeitig Coex-Risiko.

**Entscheidung: Strategie A.** Auslöser für Config-Mode (eine der Optionen):
- Boot-Flag in NVS („nächster Start = Config"), gesetzt z. B. per Doppel-Reset-Erkennung.
- Freier GPIO-Taster (falls später verbaut) beim Boot gedrückt.
- Erste 10 s nach Boot SoftAP offen; verbindet sich niemand → BLE-Betrieb starten.

---

## Architektur

```
[Handy-Browser]  ──WLAN(SoftAP)──►  [ESP32-C6]
   GET /                 → HTML/JS Single-Page (im Flash eingebettet)
   GET /api/state        → aktuelle Settings als JSON
   POST /api/set         → einzelne Settings ändern (Live-Preview)
   POST /api/save        → in NVS schreiben + (optional) reboot
```

- **SoftAP**: SSID z. B. `heartbeat-XXXX` (XXXX = MAC-Suffix), WPA2-Passwort
  (nicht offen — sonst stellt's am Festival jeder um). Captive-Portal optional.
- **HTTP-Server**: `esp_http_server`. Seite als embedded asset
  (`target_add_binary_data` / `EMBED_FILES` im CMake) — kein SPIFFS nötig.
- **Frontend**: eine `index.html` mit minimal JS (Vanilla, keine Frameworks),
  Slider/Dropdowns, schickt `fetch()` an `/api/set` für Live-Vorschau.
- **State**: zentrale `settings_t`-Struktur, von Pulse-Task gelesen
  (volatile/Mutex), via NVS persistiert.

---

## Einstellbare Parameter (settings_t)

| Feld | Typ | Bereich | Wirkung |
|---|---|---|---|
| `mode` | enum | 0..MODE_COUNT-1 | aktiver Effekt |
| `autocycle` | bool | – | Auto-Cycle an/aus |
| `autocycle_ms` | u32 | 3000..300000 | Cycle-Intervall |
| `brightness` | float | 0..1 | ersetzt `MAX_BRIGHT`-Cap |
| `gamma` | float | 1.8..2.6 | Gamma |
| `grad_strength` | float | 0..1 | radialer Falloff |
| `spread_ms` | float | 0..30 | Pulsausbreitung |
| `color_primary` | RGB/Hue | – | Grundfarbe für Nicht-Rainbow-Modi |
| `h10_mac[6]` | bytes | – | fester H10 (statt erstes HRS-Gerät) |
| `lock_to_mac` | bool | – | MAC-Lock an/aus |

→ Aktuell sind das `#define`s; fürs Webinterface in `settings_t` + NVS wandern,
und die `render_*`/`mode_params` lesen aus `settings` statt aus Konstanten.

---

## Nötige sdkconfig-Änderungen (wenn WLAN dazukommt)

- `CONFIG_ESP_WIFI_ENABLED=y` (aktuell `n`)
- SoftAP/HTTP: `CONFIG_HTTPD_*` Defaults reichen meist
- Coex **nur** bei Strategie B: `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=y`
- NVS ist schon aktiv (BLE braucht's ohnehin)

Nach Änderung an `sdkconfig.defaults`: `rm sdkconfig && idf.py build` (Defaults
greifen sonst nicht auf bestehendem sdkconfig).

---

## Umsetzungs-Reihenfolge (Vorschlag)

1. `#define`-Parameter → `settings_t` + NVS-Load/Save (noch ohne WLAN, Default = jetzige Werte).
2. Render-Code auf `settings` umstellen, am H10 verifizieren (keine Regression).
3. Config-Mode-Gerüst: BLE stoppen → SoftAP → HTTP „Hello" → Reboot. Coex-frei testen.
4. `/api/state` + `/api/set` + NVS-Save.
5. Frontend `index.html` (Slider/Dropdown), Live-Preview.
6. Auslöser final festlegen (Doppel-Reset / GPIO / Timeout).

---

## Offene Punkte
- Auslöser für Config-Mode endgültig wählen (Hardware-abhängig).
- SoftAP-Passwort-Handling (fix vs. generiert).
- Mehrere Boards: gleiche Firmware, MAC-Suffix in SSID → unterscheidbar.
