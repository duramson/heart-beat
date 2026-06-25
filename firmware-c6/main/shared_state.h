/*
 * shared_state.h -- Brücke zwischen BLE-Host-Task und Display-Task.
 *
 * Die beiden Hälften (BLE/HRS schreibt, Display liest) kommunizieren nur über
 * diese wenigen volatile-Variablen. Wer hier schreibt, dokumentiert das im
 * jeweiligen Modul.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Default-Periode, bis echte HR-Daten ankommen (ms) */
#define DEFAULT_PERIOD_MS  1000

/* ---------- Geteilter Zustand: BLE-Host-Task -> Display-Task ---------- */
extern volatile uint16_t target_period_ms;  /* aktuelle Schlag-Periode (ms)      */
extern volatile int64_t  last_data_ms;       /* Zeitpunkt letzte HR-Notification   */
extern volatile bool     have_link;          /* HRS abonniert, Herz laeuft         */
extern volatile int64_t  t_connected_ms;     /* Zeitpunkt erfolgreiches Subscribe  */
extern volatile int64_t  t_disconnected_ms;  /* Zeitpunkt Verbindungsverlust       */

/* Millisekunden seit Boot (esp_timer) */
int64_t now_ms(void);
