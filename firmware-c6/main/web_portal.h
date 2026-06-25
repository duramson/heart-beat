/*
 * web_portal.h -- WiFi-Soft-AP + HTTP-Portal zur Modus-Auswahl.
 *
 * Eigenstaendiges Modul: bringt einen WLAN-Access-Point hoch und serviert eine
 * kleine Seite, auf der man den Effekt-Modus (aus der effects.c-Registry)
 * waehlt. Bewusst von der AKTIVIERUNG entkoppelt -- wer start()/stop() ruft
 * (Boot-Fenster, Taster, "kein Gurt"-Idle, ...) wird spaeter festgelegt.
 *
 * WICHTIG (Coexistence): Solange der AP laeuft, teilen sich WLAN und BLE das
 * Funkmodul. Das kann die H10-Verbindung stoeren (0x3e-Abbrueche) -- siehe
 * sdkconfig.defaults. Darum NICHT automatisch starten, sondern gezielt.
 */
#pragma once

#include <stdbool.h>

/* AP hochfahren + HTTP-Server starten. SSID/Passwort siehe web_portal.c.
 * Idempotent: mehrfacher Aufruf ist ein No-op, solange schon aktiv.
 * Rueckgabe true bei Erfolg. */
bool web_portal_start(void);

/* HTTP-Server stoppen + WLAN abschalten -> Funkmodul gehoert wieder dem BLE. */
void web_portal_stop(void);

/* Laeuft das Portal gerade? */
bool web_portal_active(void);
