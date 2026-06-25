/*
 * ble_hrs.h -- BLE-Central fuer den Polar H10 (Standard Heart Rate Service).
 *
 * Startet den NimBLE-Host, scannt auf die HRS-UUID, verbindet, abonniert die
 * HR-Measurement-Characteristic und schreibt Puls/Verbindungs-Status nach
 * shared_state. Sonst keine oeffentliche Schnittstelle.
 */
#pragma once

/* NimBLE-Host-Stack initialisieren und Scan starten. Einmal aus app_main. */
void ble_central_start(void);
