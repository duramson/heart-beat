/*
 * effects.h -- Display-Haelfte: rendert den SK6812-Strang.
 *
 * Geometrie, Farb-Helfer, Puls-Engine, alle Effekt-Modi und die
 * Status-Anzeigen (Haken/X/Spinner/Atmen) leben in effects.c. Die einzige
 * Kopplung nach aussen ist der Display-Task (liest shared_state) plus die
 * Modus-Registry fuer das geplante Web-Portal.
 */
#pragma once

/* FreeRTOS-Task: initialisiert LED/Geometrie und rendert in Endlosschleife.
 * Per xTaskCreate starten. */
void display_task(void *arg);

/* ---------- Modus-Registry (fuers Web-Portal) ---------- */
int          display_mode_count(void);          /* Anzahl Effekt-Modi          */
const char  *display_mode_name(int mode);       /* Anzeigename oder "?"         */
void         display_set_mode(int mode);         /* aktiven Modus setzen (no-op bei Bereichsfehler) */
int          display_mode_current(void);         /* aktuell aktiver Modus-Index */
