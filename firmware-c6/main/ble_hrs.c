/*
 * ble_hrs.c -- BLE-Central / Polar H10 (Heart Rate Service).
 *
 * Ablauf: scan (HRS-UUID filtern, optional auf MAC locken) -> connect ->
 * Service/Characteristic/Descriptor-Discovery -> CCCD schreiben (Notifications
 * an) -> jede Notification per parse_hrm in target_period_ms uebersetzen.
 * Disconnect startet den Scan neu. Geschrieben wird ausschliesslich in
 * shared_state; die Display-Seite liest dort.
 */
#include <string.h>

#include "esp_log.h"

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"

#include "ble_hrs.h"
#include "shared_state.h"

static const char *TAG = "ble";

/* ---------- BLE UUIDs (Heart Rate Service) ---------- */
#define UUID_HRS        0x180D   /* Heart Rate Service          */
#define UUID_HRM        0x2A37   /* Heart Rate Measurement char */
#define UUID_CCCD       0x2902   /* Client Char Config Descr.   */

/* DEBUG: 1 = nur scannen + alle Geraete auflisten (kein Verbinden),
 *        um den richtigen H10 (Name/MAC) zu identifizieren.            */
#define DEBUG_SCAN_ONLY 0

/* Optional fest auf EINEN Gurt verbinden (sonst: erstes HRS-Geraet).
 * Dazu strap_mac.example.h nach strap_mac.h kopieren und die eigene MAC
 * eintragen -- strap_mac.h ist gitignored, die MAC bleibt lokal.       */
#if __has_include("strap_mac.h")
#include "strap_mac.h"
#endif
#ifdef STRAP_MAC
#define LOCK_TO_MAC 1
static const uint8_t target_mac[6] = STRAP_MAC;   /* little-endian */
#else
#define LOCK_TO_MAC 0
#endif

/* Robustere Verbindungsparameter (Supervision-Timeout 4 s) */
static const struct ble_gap_conn_params conn_params = {
	.scan_itvl = 0x0010,
	.scan_window = 0x0010,
	.itvl_min = 24,                 /* 30 ms */
	.itvl_max = 40,                 /* 50 ms */
	.latency = 0,
	.supervision_timeout = 400,     /* 4000 ms */
	.min_ce_len = 0,
	.max_ce_len = 0,
};

/* ---------- BLE-Laufzeitzustand ---------- */
static uint8_t  own_addr_type;
static uint16_t hrm_val_handle;
static uint16_t hrm_cccd_handle;
static uint16_t svc_start_handle;
static uint16_t svc_end_handle;

static int  gap_event(struct ble_gap_event *event, void *arg);
static void start_scan(void);
extern void ble_store_config_init(void);

/* ---------- HR-Measurement parsen (Standard-HRS-Format) ---------- */
static void parse_hrm(const uint8_t *d, uint16_t len)
{
	if (len < 2) {
		return;
	}

	uint8_t flags = d[0];
	uint16_t idx = 1;

	/* HR-Wert: 8 oder 16 Bit (Flag-Bit 0) */
	uint16_t hr;
	if (flags & 0x01) {
		if (idx + 1 >= len) {
			return;
		}
		hr = d[idx] | (d[idx + 1] << 8);
		idx += 2;
	} else {
		hr = d[idx];
		idx += 1;
	}

	/* Energy Expended (Flag-Bit 3) -> 2 Byte ueberspringen */
	if (flags & 0x08) {
		idx += 2;
	}

	/* RR-Intervalle (Flag-Bit 4): neuestes = letztes Paar */
	bool got_rr = false;
	if (flags & 0x10) {
		while (idx + 1 < len) {
			uint16_t rr = d[idx] | (d[idx + 1] << 8);  /* Einheit 1/1024 s */
			idx += 2;
			uint32_t rr_ms = ((uint32_t)rr * 1000u) / 1024u;
			if (rr_ms > 250u && rr_ms < 2000u) {        /* 30..240 bpm */
				target_period_ms = (uint16_t)rr_ms;
				got_rr = true;
			}
		}
	}

	if (!got_rr && hr > 0) {
		target_period_ms = (uint16_t)(60000u / hr);
	}

	/* Nur ein echter Schlag zaehlt als frische Daten. Sonst frischt der H10
	 * off-body (HR=0 / Rauschen) den Timestamp auf, der Dropout-Timeout greift
	 * nie und das Herz "dreht durch" statt ins Atmen zu fallen. */
	bool valid = got_rr || hr > 0;
	if (valid) {
		last_data_ms = now_ms();
	}
	ESP_LOGI(TAG, "HR %u bpm  Periode %u ms%s",
		 hr, target_period_ms, valid ? "" : "  (ignoriert)");
}

/* ---------- GATT Discovery: Descriptors -> CCCD finden & abonnieren ---------- */
static int on_disc_dsc(uint16_t conn_handle, const struct ble_gatt_error *error,
		       uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc, void *arg)
{
	if (error->status == 0 && dsc &&
	    ble_uuid_u16(&dsc->uuid.u) == UUID_CCCD) {
		hrm_cccd_handle = dsc->handle;
	}

	if (error->status == BLE_HS_EDONE) {
		if (hrm_cccd_handle != 0) {
			uint16_t en = 1;   /* Notifications einschalten (0x0001, LE) */
			ble_gattc_write_flat(conn_handle, hrm_cccd_handle,
					     &en, sizeof(en), NULL, NULL);
			ESP_LOGI(TAG, "HRS abonniert - Herz laeuft");
			have_link = true;
			t_connected_ms = now_ms();
			last_data_ms = now_ms();
		} else {
			ESP_LOGW(TAG, "Kein CCCD gefunden");
		}
	}
	return 0;
}

static int on_disc_chr(uint16_t conn_handle, const struct ble_gatt_error *error,
		       const struct ble_gatt_chr *chr, void *arg)
{
	if (error->status == 0 && chr) {
		hrm_val_handle = chr->val_handle;
	}
	if (error->status == BLE_HS_EDONE) {
		if (hrm_val_handle != 0) {
			ble_gattc_disc_all_dscs(conn_handle, hrm_val_handle,
						svc_end_handle, on_disc_dsc, NULL);
		} else {
			ESP_LOGW(TAG, "Keine HR-Measurement-Characteristic");
		}
	}
	return 0;
}

static int on_disc_svc(uint16_t conn_handle, const struct ble_gatt_error *error,
		       const struct ble_gatt_svc *svc, void *arg)
{
	if (error->status == 0 && svc) {
		svc_start_handle = svc->start_handle;
		svc_end_handle = svc->end_handle;
	}
	if (error->status == BLE_HS_EDONE) {
		/* erst JETZT (Service-Disc fertig) die naechste Prozedur starten */
		if (svc_end_handle != 0) {
			ble_gattc_disc_chrs_by_uuid(conn_handle, svc_start_handle,
						    svc_end_handle, BLE_UUID16_DECLARE(UUID_HRM),
						    on_disc_chr, NULL);
		} else {
			ESP_LOGW(TAG, "HRS-Service nicht gefunden");
		}
	} else if (error->status != 0) {
		ESP_LOGW(TAG, "Service-Discovery-Fehler %d", error->status);
	}
	return 0;
}

/* ---------- Scan: Advertising auf HRS-UUID pruefen ---------- */
static bool adv_has_hrs(const struct ble_hs_adv_fields *f)
{
	for (int i = 0; i < f->num_uuids16; i++) {
		if (ble_uuid_u16(&f->uuids16[i].u) == UUID_HRS) {
			return true;
		}
	}
	return false;
}

static void start_scan(void)
{
	struct ble_gap_disc_params dp = { 0 };
	dp.filter_duplicates = 1;
	dp.passive = 0;

	int rc = ble_gap_disc(own_addr_type, BLE_HS_FOREVER, &dp, gap_event, NULL);
	if (rc != 0) {
		ESP_LOGE(TAG, "ble_gap_disc rc=%d", rc);
	} else {
		ESP_LOGI(TAG, "Scanne nach HRS-Gurt (%s)... (Elektroden anfeuchten, Polar-App schliessen)",
			 LOCK_TO_MAC ? "MAC-Lock aktiv" : "kein MAC-Lock: erster Gurt gewinnt");
	}
}

/* ---------- Zentrales GAP-Event ---------- */
static int gap_event(struct ble_gap_event *event, void *arg)
{
	switch (event->type) {
	case BLE_GAP_EVENT_DISC: {
		struct ble_hs_adv_fields fields;
		if (ble_hs_adv_parse_fields(&fields, event->disc.data,
					    event->disc.length_data) != 0) {
			return 0;
		}
		bool hrs = adv_has_hrs(&fields);
#if DEBUG_SCAN_ONLY
		char name[32] = { 0 };
		if (fields.name != NULL && fields.name_len > 0) {
			int n = fields.name_len < 31 ? fields.name_len : 31;
			memcpy(name, fields.name, n);
		}
		const uint8_t *a = event->disc.addr.val;   /* little-endian */
		ESP_LOGI(TAG, "ADV %02x:%02x:%02x:%02x:%02x:%02x  rssi=%4d  hrs=%d  name='%s'",
			 a[5], a[4], a[3], a[2], a[1], a[0],
			 event->disc.rssi, hrs, name);
		return 0;
#else
		if (hrs) {
#if LOCK_TO_MAC
			if (memcmp(event->disc.addr.val, target_mac, 6) != 0) {
				return 0;   /* nicht mein Gurt */
			}
#endif
			ESP_LOGI(TAG, "Heart-Rate-Geraet gefunden - verbinde");
			ble_gap_disc_cancel();
			ble_gap_connect(own_addr_type, &event->disc.addr,
					30000, &conn_params, gap_event, NULL);
		}
		return 0;
#endif
	}

	case BLE_GAP_EVENT_CONNECT:
		if (event->connect.status == 0) {
			ESP_LOGI(TAG, "Verbunden - starte Discovery");
			hrm_val_handle = 0;
			hrm_cccd_handle = 0;
			svc_start_handle = 0;
			svc_end_handle = 0;
			ble_gattc_disc_svc_by_uuid(event->connect.conn_handle,
						   BLE_UUID16_DECLARE(UUID_HRS),
						   on_disc_svc, NULL);
		} else {
			ESP_LOGW(TAG, "Connect fehlgeschlagen (0x%x) - scanne neu",
				 event->connect.status);
			start_scan();
		}
		return 0;

	case BLE_GAP_EVENT_DISCONNECT:
		ESP_LOGI(TAG, "Getrennt (0x%x) - scanne neu", event->disconnect.reason);
		have_link = false;
		t_disconnected_ms = now_ms();
		start_scan();
		return 0;

	case BLE_GAP_EVENT_NOTIFY_RX:
		if (event->notify_rx.attr_handle == hrm_val_handle) {
			uint8_t buf[32];
			uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
			if (len > sizeof(buf)) {
				len = sizeof(buf);
			}
			if (ble_hs_mbuf_to_flat(event->notify_rx.om, buf, len, &len) == 0) {
				parse_hrm(buf, len);
			}
		}
		return 0;

	default:
		return 0;
	}
}

/* ---------- NimBLE Host-Callbacks ---------- */
static void on_sync(void)
{
	ble_hs_util_ensure_addr(0);
	ble_hs_id_infer_auto(0, &own_addr_type);
	start_scan();
}

static void on_reset(int reason)
{
	ESP_LOGE(TAG, "BLE-Reset, Grund %d", reason);
}

static void ble_host_task(void *param)
{
	nimble_port_run();          /* laeuft bis nimble_port_stop() */
	nimble_port_freertos_deinit();
}

/* ---------- Oeffentlich: Stack starten ---------- */
void ble_central_start(void)
{
	ESP_ERROR_CHECK(nimble_port_init());
	ble_hs_cfg.sync_cb = on_sync;
	ble_hs_cfg.reset_cb = on_reset;
	ble_svc_gap_init();
	ble_svc_gap_device_name_set("heartbeat");
	ble_store_config_init();
	nimble_port_freertos_init(ble_host_task);
}
