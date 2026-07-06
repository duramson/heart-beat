/* ble_hrs.h -- BLE-Central (Heart Rate Service) fuer die Zephyr-Schale. */
#pragma once

/* Stack starten: scannt nach dem HRS-Gurt, verbindet, abonniert Notifications.
 * Schreibt ausschliesslich in shared_state. Nicht-blockierend. */
int ble_central_start(void);
