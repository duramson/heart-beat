/*
 * Heart.beat();  -  Firmware v2.0  (ESP-IDF / NimBLE)
 *
 * Polar H10 (BLE Heart Rate Service) -> XIAO ESP32-C6 -> Lub-dub Puls.
 * Ziel-Board: esp32c6   |   Build: idf.py set-target esp32c6 && idf.py build
 *
 * app_main verdrahtet nur die zwei entkoppelten Haelften:
 *   - ble_hrs.c   liest den Polar H10 und schreibt nach shared_state
 *   - effects.c   rendert daraus den SK6812-Strang (eigener Task)
 */
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ble_hrs.h"
#include "effects.h"
#include "web_portal.h"

/* Web-Portal zum Testen automatisch beim Boot starten? Default AUS, damit der
 * H10-Link stabil bleibt (WLAN+BLE-Coex stoert ihn). Spaetere Aktivierung
 * (Taster, "kein Gurt"-Idle, ...) ist noch offen -> dann web_portal_start(). */
#define WEB_PORTAL_AUTOSTART  0

static const char *TAG = "heartbeat";

void app_main(void)
{
	ESP_LOGI(TAG, "Heart.beat() startet");

	/* NVS wird vom BLE-Stack benoetigt */
	esp_err_t ret = nvs_flash_init();
	if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		ESP_ERROR_CHECK(nvs_flash_erase());
		ESP_ERROR_CHECK(nvs_flash_init());
	}

	/* Display-Engine als eigener Task (LED-Ausgabe laeuft unabhaengig vom BLE) */
	xTaskCreate(display_task, "display", 4096, NULL, 5, NULL);

	/* NimBLE-Central starten (scannt + verbindet den H10) */
	ble_central_start();

#if WEB_PORTAL_AUTOSTART
	/* Nur zum Testen: AP 'Heart.beat' -> http://192.168.4.1/ */
	web_portal_start();
#endif
}
