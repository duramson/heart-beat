/*
 * strap_mac.example.h -- Vorlage fuer den optionalen MAC-Lock.
 *
 * Ohne strap_mac.h verbindet sich das Herz mit dem ERSTEN Heart-Rate-Gurt,
 * den es findet. Auf einem Festival greift es so auch fremde Gurte -- dann:
 *
 *   1. Diese Datei nach strap_mac.h kopieren (gleicher Ordner; gilt fuer
 *      den C6- UND den nRF-Port, strap_mac.h ist gitignored).
 *   2. Die MAC des eigenen Gurts eintragen, als little-endian Byte-Array:
 *      aa:bb:cc:dd:ee:ff  ->  { 0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa }
 *      (MAC herausfinden: DEBUG_SCAN_ONLY 1 in firmware-c6/main/ble_hrs.c
 *      listet alle Geraete im Log.)
 *   3. Komplett neu bauen (idf.py fullclean bzw. west build -p always) --
 *      eine neu angelegte Header-Datei bemerkt der inkrementelle Build nicht.
 */
#pragma once

#define STRAP_MAC { 0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa }
