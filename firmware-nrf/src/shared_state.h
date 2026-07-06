/*
 * shared_state.h -- Bruecke zwischen BLE-Thread und Display-Schleife (Zephyr).
 *
 * Spiegelbild von firmware-c6/main/shared_state.h: BLE/HRS schreibt, die
 * Display-Seite (main.c) liest. Nur diese wenigen volatile-Variablen.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Default-Periode, bis echte HR-Daten ankommen (ms) */
#define DEFAULT_PERIOD_MS  1000

/* ---------- Geteilter Zustand: BLE -> Display ---------- */
extern volatile uint16_t target_period_ms;   /* aktuelle Schlag-Periode (ms)      */
extern volatile int64_t  last_data_ms;       /* Zeitpunkt letzte HR-Notification  */
extern volatile bool     have_link;          /* HRS abonniert, Herz laeuft        */
extern volatile int64_t  t_connected_ms;     /* Zeitpunkt erfolgreiches Subscribe */
extern volatile int64_t  t_disconnected_ms;  /* Zeitpunkt Verbindungsverlust      */

/* IMU -> Display: Tap-Feedback (Status-LED flackert kurz bis zu diesem Zeitpunkt) */
extern volatile int64_t  tap_feedback_until_ms;

/* Millisekunden seit Boot (k_uptime_get) */
int64_t now_ms(void);
