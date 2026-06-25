/* web_portal.c -- WiFi-Soft-AP + HTTP-Portal zur Modus-Auswahl. */
#include "web_portal.h"

#include <string.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"

#include "effects.h"

static const char *TAG = "portal";

/* ---- AP-Zugangsdaten (offenes/einfaches Festival-Setup) ---- */
#define AP_SSID      "Heart.beat"
#define AP_PASS      "herzschlag"   /* >= 8 Zeichen, sonst faellt der AP auf offen zurueck */
#define AP_CHANNEL   6
#define AP_MAX_CONN  4

static httpd_handle_t  server;
static esp_netif_t    *ap_netif;
static bool            active;

/* ---------- HTTP-Handler ---------- */

/* Baut die Modus-Seite in buf. Gibt die geschriebene Laenge zurueck. */
static int build_page(char *buf, size_t cap)
{
	int cur = display_mode_current();
	int n   = display_mode_count();
	int len = snprintf(buf, cap,
		"<!doctype html><html><head><meta charset=utf-8>"
		"<meta name=viewport content='width=device-width,initial-scale=1'>"
		"<title>Heart.beat</title><style>"
		"body{background:#111;color:#eee;font-family:sans-serif;margin:0;padding:20px;text-align:center}"
		"h1{color:#ff3b5c}"
		"a{display:block;margin:8px auto;max-width:320px;padding:14px;border-radius:10px;"
		"background:#222;color:#eee;text-decoration:none;font-size:18px}"
		".on{background:#ff3b5c;color:#fff;font-weight:bold}"
		"</style></head><body><h1>&#10084; Heart.beat</h1><p>Effekt waehlen:</p>");

	for (int i = 0; i < n && len < (int)cap; i++) {
		len += snprintf(buf + len, cap - len,
			"<a class='%s' href='/set?m=%d'>%s</a>",
			(i == cur) ? "on" : "", i, display_mode_name(i));
	}
	len += snprintf(buf + len, cap - len, "</body></html>");
	return len;
}

static esp_err_t root_get(httpd_req_t *req)
{
	static char page[4096];
	int len = build_page(page, sizeof(page));
	httpd_resp_set_type(req, "text/html");
	return httpd_resp_send(req, page, len);
}

static esp_err_t set_get(httpd_req_t *req)
{
	char q[32];
	if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
		char val[8];
		if (httpd_query_key_value(q, "m", val, sizeof(val)) == ESP_OK) {
			int m = atoi(val);
			display_set_mode(m);
			ESP_LOGI(TAG, "Modus per Web -> %d (%s)", m, display_mode_name(m));
		}
	}
	/* Zurueck zur Startseite (PRG-Pattern, kein Reload-Doppelpost) */
	httpd_resp_set_status(req, "303 See Other");
	httpd_resp_set_hdr(req, "Location", "/");
	return httpd_resp_send(req, NULL, 0);
}

/* ---------- WLAN-Soft-AP ---------- */

static bool wifi_ap_up(void)
{
	/* esp_netif + Default-Eventloop nur einmal anlegen (idempotent). */
	esp_err_t e = esp_netif_init();
	if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
		return false;
	}
	e = esp_event_loop_create_default();
	if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
		return false;
	}
	if (!ap_netif) {
		ap_netif = esp_netif_create_default_wifi_ap();
	}

	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	if (esp_wifi_init(&cfg) != ESP_OK) {
		return false;
	}

	wifi_config_t ap = { 0 };
	strlcpy((char *)ap.ap.ssid, AP_SSID, sizeof(ap.ap.ssid));
	ap.ap.ssid_len = strlen(AP_SSID);
	strlcpy((char *)ap.ap.password, AP_PASS, sizeof(ap.ap.password));
	ap.ap.channel        = AP_CHANNEL;
	ap.ap.max_connection = AP_MAX_CONN;
	ap.ap.authmode = (strlen(AP_PASS) >= 8) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

	if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK ||
	    esp_wifi_set_config(WIFI_IF_AP, &ap) != ESP_OK ||
	    esp_wifi_start() != ESP_OK) {
		return false;
	}
	ESP_LOGI(TAG, "AP '%s' aktiv -> http://192.168.4.1/", AP_SSID);
	return true;
}

static void wifi_ap_down(void)
{
	esp_wifi_stop();
	esp_wifi_deinit();
}

/* ---------- oeffentliche API ---------- */

bool web_portal_start(void)
{
	if (active) {
		return true;
	}
	if (!wifi_ap_up()) {
		ESP_LOGE(TAG, "WLAN-AP-Start fehlgeschlagen");
		wifi_ap_down();
		return false;
	}

	httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
	hc.lru_purge_enable = true;
	if (httpd_start(&server, &hc) != ESP_OK) {
		ESP_LOGE(TAG, "HTTP-Server-Start fehlgeschlagen");
		wifi_ap_down();
		return false;
	}
	httpd_uri_t root = { .uri = "/",    .method = HTTP_GET, .handler = root_get };
	httpd_uri_t set  = { .uri = "/set", .method = HTTP_GET, .handler = set_get  };
	httpd_register_uri_handler(server, &root);
	httpd_register_uri_handler(server, &set);

	active = true;
	ESP_LOGI(TAG, "Portal bereit");
	return true;
}

void web_portal_stop(void)
{
	if (!active) {
		return;
	}
	if (server) {
		httpd_stop(server);
		server = NULL;
	}
	wifi_ap_down();
	active = false;
	ESP_LOGI(TAG, "Portal gestoppt - Funk gehoert wieder dem BLE");
}

bool web_portal_active(void)
{
	return active;
}
