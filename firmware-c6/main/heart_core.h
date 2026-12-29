/*
 * heart_core.h -- Portabler Kern (ESP-IDF + Zephyr teilen ihn).
 *
 * Der Kern kennt KEINE Plattform: er bekommt Zeit/Verbindungs-Status als
 * heart_input_t herein und rendert einen RGB-Framebuffer heraus. Die
 * Plattform-Schale (ESP-IDF: effects.c via led_strip; spaeter Zephyr via
 * ws2812) schiebt den Framebuffer auf die LEDs und treibt den Task.
 *
 * Damit ist die gesamte Optik (Puls-Engine, Effekt-Modi, Status-Anzeigen,
 * Geometrie, Farben) genau einmal vorhanden und auf beiden Ports identisch.
 * Siehe Memory "portable-core-rule".
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

/* Anzahl LEDs im Pixel-Herz (fest verdrahtete Geometrie im Kern). */
#define HEART_NUM_PIXELS 34

/* Ein Pixel, fertig fuer die LEDs (Gamma + Helligkeits-Cap schon angewandt). */
typedef struct { uint8_t r, g, b; } rgb_t;

/* Eingaben pro Frame -- die Plattform-Schale fuellt das aus shared_state + Uhr. */
typedef struct {
	int64_t  now_ms;             /* Millisekunden seit Boot              */
	float    dt_ms;              /* vergangene Zeit seit letztem Frame   */
	bool     have_link;          /* HRS abonniert, Herz laeuft           */
	bool     data;               /* have_link UND frische HR-Daten       */
	uint16_t target_period_ms;   /* aktuelle Schlag-Periode              */
	int64_t  t_connected_ms;     /* Zeitpunkt erfolgreiches Subscribe    */
	int64_t  t_disconnected_ms;  /* Zeitpunkt Verbindungsverlust         */

	/* IMU (nur Sense-Port). Achsen in HERZ-Koordinaten: +x = rechts,
	 * +y = unten (Reihen wachsen nach unten), +z = aus der Herz-Flaeche
	 * heraus; Einheit g. Ohne IMU (C6): have_imu = false lassen -- die
	 * IMU-Modi laufen dann mit neutralen Defaults weiter (Schwerkraft
	 * haengt nach unten, keine Shake-Energie). */
	bool     have_imu;
	float    accel_x;
	float    accel_y;
	float    accel_z;
} heart_input_t;

/* Einmal vor dem ersten Tick: Geometrie vorrechnen + PRNG seeden
 * (Seed z.B. aus now_ms(), damit Funken ueber Boots variieren). */
void heart_init(uint32_t rng_seed);

/* Einen Frame rendern: fuellt out[] vollstaendig.
 * Rueckgabe: vorgeschlagene Wartezeit bis zum naechsten Frame (ms) -- im
 * Tiefen-Idle hoeher, damit die Plattform CPU/Strom sparen kann. */
int heart_tick(const heart_input_t *in, rgb_t out[HEART_NUM_PIXELS]);

/* ---------- Modus-Registry (fuer Web-Portal / Remote / Taster) ---------- */
int          heart_mode_count(void);        /* Anzahl Effekt-Modi          */
const char  *heart_mode_name(int mode);     /* Anzeigename oder "?"         */
void         heart_set_mode(int mode);      /* aktiven Modus setzen         */
int          heart_mode_current(void);      /* aktueller Modus-Index        */
