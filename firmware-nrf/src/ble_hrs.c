/*
 * ble_hrs.c -- BLE-Central / Polar H10 (Heart Rate Service), Zephyr-Ausgabe.
 *
 * Spiegelbild von firmware-c6/main/ble_hrs.c (NimBLE), nur mit Zephyr-Host:
 * scan (HRS-UUID im Advertising, optional auf MAC locken) -> connect ->
 * Discovery-Kette Service -> Characteristic -> CCC -> subscribe -> jede
 * Notification per parse_hrm in target_period_ms uebersetzen. Disconnect
 * startet den Scan neu. Geschrieben wird ausschliesslich in shared_state.
 *
 * Geruest nach zephyr/samples/bluetooth/central_hr (Discovery-Kette laeuft
 * sequenziell ueber EINE bt_gatt_discover_params-Instanz weiter).
 *
 * Teile dieser Datei (Scan-, Connect- und Discovery-Geruest) stammen aus
 * diesem Zephyr-Sample:
 *
 *   Copyright (c) 2015-2016 Intel Corporation
 *   SPDX-License-Identifier: Apache-2.0
 *
 * Gegenueber dem Sample geaendert: optionaler MAC-Lock, eigener HRM-Parser
 * (RR-Intervalle), Anbindung an shared_state, kein Logging.
 * Lizenztext: LICENSES/Apache-2.0.txt im Repo-Root.
 */
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/sys/byteorder.h>

#include "ble_hrs.h"
#include "shared_state.h"

/* Optional fest auf EINEN Gurt verbinden (sonst: erstes HRS-Geraet), damit
 * das Herz auf dem Festival keine fremden Gurte greift. Die MAC kommt wie
 * beim C6 aus firmware-c6/main/strap_mac.h (gitignored; Vorlage:
 * strap_mac.example.h) -- der Ordner liegt im Include-Pfad. */
#if __has_include("strap_mac.h")
#include "strap_mac.h"
#endif
#ifdef STRAP_MAC
#define LOCK_TO_MAC 1
static const uint8_t target_mac[6] = STRAP_MAC;   /* little-endian */
#else
#define LOCK_TO_MAC 0
#endif

static struct bt_conn *default_conn;

static struct bt_uuid_16 discover_uuid = BT_UUID_INIT_16(0);
static struct bt_gatt_discover_params discover_params;
static struct bt_gatt_subscribe_params subscribe_params;

static void start_scan(void);

/* ---------- HR-Measurement parsen (Standard-HRS-Format, wie C6) ---------- */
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

	/* Nur ein echter Schlag zaehlt als frische Daten (H10 off-body: HR=0). */
	if (got_rr || hr > 0) {
		last_data_ms = now_ms();
	}
}

/* ---------- Notifications ---------- */
static uint8_t notify_func(struct bt_conn *conn,
			   struct bt_gatt_subscribe_params *params,
			   const void *data, uint16_t length)
{
	if (!data) {
		/* Unsubscribed (z.B. beim Disconnect) */
		params->value_handle = 0U;
		return BT_GATT_ITER_STOP;
	}
	parse_hrm(data, length);
	return BT_GATT_ITER_CONTINUE;
}

/* ---------- Discovery-Kette: HRS-Service -> HRM-Char -> CCC -> subscribe ---------- */
static uint8_t discover_func(struct bt_conn *conn,
			     const struct bt_gatt_attr *attr,
			     struct bt_gatt_discover_params *params)
{
	int err;

	if (!attr) {
		/* Kette lief leer -> Gegenstelle ist doch kein (ganzer) HRS-Gurt */
		(void)memset(params, 0, sizeof(*params));
		return BT_GATT_ITER_STOP;
	}

	if (!bt_uuid_cmp(discover_params.uuid, BT_UUID_HRS)) {
		/* Service gefunden -> HRM-Characteristic darin suchen */
		memcpy(&discover_uuid, BT_UUID_HRS_MEASUREMENT, sizeof(discover_uuid));
		discover_params.uuid = &discover_uuid.uuid;
		discover_params.start_handle = attr->handle + 1;
		discover_params.type = BT_GATT_DISCOVER_CHARACTERISTIC;

		err = bt_gatt_discover(conn, &discover_params);
		if (err) {
			(void)err;
		}
	} else if (!bt_uuid_cmp(discover_params.uuid, BT_UUID_HRS_MEASUREMENT)) {
		/* Characteristic gefunden -> deren CCC-Descriptor suchen */
		memcpy(&discover_uuid, BT_UUID_GATT_CCC, sizeof(discover_uuid));
		discover_params.uuid = &discover_uuid.uuid;
		discover_params.start_handle = attr->handle + 2;
		discover_params.type = BT_GATT_DISCOVER_DESCRIPTOR;
		subscribe_params.value_handle = bt_gatt_attr_value_handle(attr);

		err = bt_gatt_discover(conn, &discover_params);
		if (err) {
			(void)err;
		}
	} else {
		/* CCC gefunden -> Notifications abonnieren: Herz laeuft */
		subscribe_params.notify = notify_func;
		subscribe_params.value = BT_GATT_CCC_NOTIFY;
		subscribe_params.ccc_handle = attr->handle;

		err = bt_gatt_subscribe(conn, &subscribe_params);
		if (err == 0 || err == -EALREADY) {
			have_link = true;
			t_connected_ms = now_ms();
			last_data_ms = now_ms();
		}
		return BT_GATT_ITER_STOP;
	}

	return BT_GATT_ITER_STOP;
}

/* ---------- Scan: Advertising auf HRS-UUID (+ MAC-Lock) pruefen ---------- */
static bool eir_found(struct bt_data *data, void *user_data)
{
	const bt_addr_le_t *addr = user_data;

	if (data->type != BT_DATA_UUID16_SOME && data->type != BT_DATA_UUID16_ALL) {
		return true;   /* naechstes AD-Feld */
	}
	if (data->data_len % sizeof(uint16_t) != 0U) {
		return true;
	}

	for (int i = 0; i < data->data_len; i += sizeof(uint16_t)) {
		uint16_t u16;
		memcpy(&u16, &data->data[i], sizeof(u16));
		if (bt_uuid_cmp(BT_UUID_DECLARE_16(sys_le16_to_cpu(u16)), BT_UUID_HRS)) {
			continue;
		}

#if LOCK_TO_MAC
		if (memcmp(addr->a.val, target_mac, sizeof(target_mac)) != 0) {
			return false;   /* HRS ja, aber nicht mein H10 */
		}
#endif
		if (bt_le_scan_stop()) {
			return false;
		}

		int err = bt_conn_le_create(addr, BT_CONN_LE_CREATE_CONN,
					    BT_LE_CONN_PARAM_DEFAULT, &default_conn);
		if (err) {
			start_scan();
		}
		return false;   /* AD-Parsing beenden */
	}
	return true;
}

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
			 struct net_buf_simple *ad)
{
	/* Nur verbindbares Advertising interessiert */
	if (type == BT_GAP_ADV_TYPE_ADV_IND ||
	    type == BT_GAP_ADV_TYPE_ADV_DIRECT_IND) {
		bt_data_parse(ad, eir_found, (void *)addr);
	}
}

static void start_scan(void)
{
	struct bt_le_scan_param scan_param = {
		.type     = BT_LE_SCAN_TYPE_ACTIVE,
		.options  = BT_LE_SCAN_OPT_FILTER_DUPLICATE,
		.interval = BT_GAP_SCAN_FAST_INTERVAL,
		.window   = BT_GAP_SCAN_FAST_WINDOW,
	};

	(void)bt_le_scan_start(&scan_param, device_found);
}

/* ---------- Verbindungs-Lifecycle ---------- */
static void connected(struct bt_conn *conn, uint8_t conn_err)
{
	if (conn_err) {
		bt_conn_unref(default_conn);
		default_conn = NULL;
		start_scan();
		return;
	}

	if (conn == default_conn) {
		/* Discovery-Kette anstossen (Service zuerst) */
		memcpy(&discover_uuid, BT_UUID_HRS, sizeof(discover_uuid));
		discover_params.uuid = &discover_uuid.uuid;
		discover_params.func = discover_func;
		discover_params.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
		discover_params.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
		discover_params.type = BT_GATT_DISCOVER_PRIMARY;

		(void)bt_gatt_discover(default_conn, &discover_params);
	}
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	if (default_conn != conn) {
		return;
	}

	bt_conn_unref(default_conn);
	default_conn = NULL;

	have_link = false;
	t_disconnected_ms = now_ms();

	start_scan();
}

BT_CONN_CB_DEFINE(conn_callbacks) = {
	.connected = connected,
	.disconnected = disconnected,
};

/* ---------- Oeffentlich: Stack starten ---------- */
int ble_central_start(void)
{
	int err = bt_enable(NULL);

	if (err) {
		return err;
	}
	start_scan();
	return 0;
}
