/* imu_tap.h -- LSM6DS3TR-C Double-Tap-Erkennung (XIAO nRF52840 Sense). */
#pragma once

/* IMU konfigurieren (Double-Tap -> INT1) und GPIO-Interrupt scharf machen.
 * Bei jedem Double-Tap: naechster Effekt-Modus + kurzes LED-Feedback
 * (tap_feedback_until_ms in shared_state).
 * Rueckgabe 0 = ok, sonst -errno (z.B. IMU nicht gefunden). */
int imu_tap_init(void);

/* Aktuelle Beschleunigung in g (Board-Achsen des LSM6DS3TR-C) auslesen --
 * fuer die IMU-Effekte (Liquid/Sparkle), gepollt aus der Render-Schleife.
 * Rueckgabe 0 = ok; -ENODEV, solange imu_tap_init nicht erfolgreich war. */
int imu_read_accel(float *ax, float *ay, float *az);
