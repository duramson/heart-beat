/*
 * Heart.beat();  -  Firmware v1.0  (nRF Connect SDK / Zephyr)
 *
 * Polar H10 (BLE Heart Rate Service) -> XIAO nRF52840 -> Lub-dub Puls
 * Board: xiao_ble   |   Build: west build -b xiao_ble
 *
 * Ausgabestufe: 34x SK6812 (GRB) als gefuelltes Pixel-Herz, getrieben ueber
 * SPIM (ws2812-spi, Datenpin D0/P0.02 ueber AHCT-Levelshifter auf 5 V).
 * Die rote Helligkeit folgt der Lub-dub-Huellkurve; ein radialer Gradient
 * laesst den Puls vom Kern (U22) nach aussen "atmen".
 *
 * BLE/HRS/Pulse-Engine sind identisch zu v0.1 - nur die Ausgabe wechselte
 * von der Onboard-LED auf den Strang.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/uuid.h>
#include <bluetooth/scan.h>
#include <bluetooth/gatt_dm.h>
#include <bluetooth/services/hrs_client.h>
#include <math.h>
#include <string.h>

LOG_MODULE_REGISTER(heartbeat, LOG_LEVEL_INF);

/* ---------- Lub-dub Huellkurve (ms / Amplitude) ---------- */
#define LUB_TAU         55.0f     /* "lub" Pulsbreite                     */
#define DUB_OFFSET     210.0f     /* wann der "dub" kommt                 */
#define DUB_TAU         45.0f
#define DUB_AMP          0.5f
#define BASELINE        0.04f     /* leichtes Grundgluehen                */

#define DEFAULT_PERIOD_MS  1000   /* 60 bpm, solange (noch) keine Daten   */
#define DATA_TIMEOUT_MS    5000   /* danach -> Breathing-Lebenszeichen    */
#define FRAME_MS              8   /* ~120 fps                             */

/* ---------- Ausgabe: SK6812-Strang ---------- */
#define STRIP_NUM_PIXELS    34
#define MAX_BRIGHT        0.85f    /* Helligkeitsobergrenze (Sicherheitsnetz) */
#define GAMMA              2.2f    /* Gamma-Korrektur fuer weiche Fades        */
#define GRAD_STRENGTH      0.55f   /* radialer Falloff: 0 = aus, 1 = aussen dunkel  */
#define SPREAD_MS          12.0f   /* Pulsausbreitung pro Zell-Abstand nach aussen   */
#define BREATHE_MS       4000.0f   /* Dropout-Breathing-Periode                */
#define BREATHE_AMP        0.60f   /* Dropout-Breathing-Maximalhelligkeit      */
#define SELFTEST          1        /* Boot-Selbsttest (heller Lauf) an/aus     */

static const struct device *strip = DEVICE_DT_GET(DT_ALIAS(led_strip));
static struct led_rgb pixels[STRIP_NUM_PIXELS];

/* Onboard-LED nur fuer Boot-Diagnose (active-low im DTS) */
static const struct gpio_dt_spec status_led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

/* Grid-Koordinaten (col,row) je Strip-Index i=U(i+1); Mitte = (4,3) = U22 */
static const uint8_t cell_col[STRIP_NUM_PIXELS] = {
	2,3,5,6,7,6,5,4,3,2,1,1,2,3,4,5,6,7,7,6,5,4,3,2,1,2,3,4,5,6,5,4,3,4
};
static const uint8_t cell_row[STRIP_NUM_PIXELS] = {
	0,0,0,0,1,1,1,1,1,1,1,2,2,2,2,2,2,2,3,3,3,3,3,3,3,4,4,4,4,4,5,5,5,6
};
#define CENTER_COL 4.0f
#define CENTER_ROW 3.0f

/* Pro Pixel vorberechnet: Abstand zur Mitte und radialer Falloff-Faktor */
static float px_dist[STRIP_NUM_PIXELS];
static float px_falloff[STRIP_NUM_PIXELS];

static struct bt_hrs_client hrs_c;

/* ---------- Geteilter Zustand (Notify-Callback -> Main) ---------- */
static volatile uint16_t target_period_ms = DEFAULT_PERIOD_MS;
static volatile int64_t  last_data_ms;
static volatile bool     have_link;

/* ---------- Pulse-Engine ---------- */
/* Alpha-Funktion: schneller Anstieg, sanfter Abfall, Peak bei dt=tau (=1.0) */
static inline float alpha_pulse(float dt, float tau)
{
	if (dt < 0.0f) {
		return 0.0f;
	}
	float x = dt / tau;
	return x * expf(1.0f - x);
}

/* Lub-dub Huellkurve, 0..1, abhaengig von der Zeit seit Schlagbeginn */
static float envelope(float t_ms)
{
	float e = BASELINE
	        + 1.0f    * alpha_pulse(t_ms, LUB_TAU)
	        + DUB_AMP * alpha_pulse(t_ms - DUB_OFFSET, DUB_TAU);
	return (e > 1.0f) ? 1.0f : e;
}

/* Helligkeit 0..1 -> roter Kanal mit Gamma + Cap (GRB ordnet der Treiber) */
static inline uint8_t red_from(float b)
{
	if (b < 0.0f) {
		b = 0.0f;
	} else if (b > 1.0f) {
		b = 1.0f;
	}
	float v = powf(b, GAMMA) * MAX_BRIGHT * 255.0f;
	return (uint8_t)(v + 0.5f);
}

static inline void set_red(int i, float b)
{
	pixels[i].r = red_from(b);
	pixels[i].g = 0;
	pixels[i].b = 0;
}

/* ---------- HRS Notify: HR + RR auswerten ---------- */
static void hrs_notify_cb(struct bt_hrs_client *c,
			  const struct bt_hrs_client_measurement *meas, int err)
{
	if (err) {
		return;
	}

	if (meas->flags.rr_intervals_present && meas->rr_intervals_count > 0) {
		/* neuestes RR (hoechster Index) als aktuelle Periode */
		uint16_t rr = meas->rr_intervals[meas->rr_intervals_count - 1];
		uint32_t rr_ms = ((uint32_t)rr * 1000u) / 1024u;   /* 1/1024 s -> ms */
		if (rr_ms > 250u && rr_ms < 2000u) {               /* 30..240 bpm */
			target_period_ms = (uint16_t)rr_ms;
		}
	} else if (meas->hr_value > 0) {
		target_period_ms = (uint16_t)(60000u / meas->hr_value);
	}

	last_data_ms = k_uptime_get();
	LOG_INF("HR %u bpm  Periode %u ms", meas->hr_value, target_period_ms);
}

/* ---------- GATT Discovery ---------- */
static void dm_completed(struct bt_gatt_dm *dm, void *ctx)
{
	bt_hrs_client_handles_assign(dm, &hrs_c);
	bt_hrs_client_measurement_subscribe(&hrs_c, hrs_notify_cb);
	bt_gatt_dm_data_release(dm);
	have_link = true;
	LOG_INF("HRS abonniert - Herz laeuft");
}
static void dm_not_found(struct bt_conn *conn, void *ctx)
{
	LOG_WRN("Kein Heart-Rate-Service auf dem Geraet");
}
static void dm_error(struct bt_conn *conn, int err, void *ctx)
{
	LOG_ERR("Discovery-Fehler %d", err);
}
static struct bt_gatt_dm_cb dm_cb = {
	.completed         = dm_completed,
	.service_not_found = dm_not_found,
	.error_found       = dm_error,
};

/* ---------- Connection ---------- */
static void connected(struct bt_conn *conn, uint8_t err)
{
	if (err) {
		LOG_ERR("Connect fehlgeschlagen (0x%02x)", err);
		bt_scan_start(BT_SCAN_TYPE_SCAN_ACTIVE);
		return;
	}
	LOG_INF("Verbunden - starte Discovery");
	bt_gatt_dm_start(conn, BT_UUID_HRS, &dm_cb, NULL);
}
static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	LOG_INF("Getrennt (0x%02x) - scanne neu", reason);
	have_link = false;
	bt_scan_start(BT_SCAN_TYPE_SCAN_ACTIVE);
}
BT_CONN_CB_DEFINE(conn_callbacks) = {
	.connected    = connected,
	.disconnected = disconnected,
};

/* ---------- Scan (Filter auf HRS-UUID, Auto-Connect) ---------- */
static void scan_filter_match(struct bt_scan_device_info *info,
			      struct bt_scan_filter_match *match, bool connectable)
{
	LOG_INF("Heart-Rate-Geraet gefunden - verbinde");
}
static void scan_connecting_error(struct bt_scan_device_info *info)
{
	LOG_WRN("Verbindungsaufbau fehlgeschlagen");
}
BT_SCAN_CB_INIT(scan_cb, scan_filter_match, NULL, scan_connecting_error, NULL);

static int scan_init(void)
{
	struct bt_scan_init_param param = {
		.connect_if_match = 1,
	};
	bt_scan_init(&param);
	bt_scan_cb_register(&scan_cb);

	int err = bt_scan_filter_add(BT_SCAN_FILTER_TYPE_UUID, BT_UUID_HRS);
	if (err) {
		return err;
	}
	return bt_scan_filter_enable(BT_SCAN_UUID_FILTER, false);
}

/* ---------- Geometrie vorberechnen ---------- */
static void geometry_init(void)
{
	float maxd = 0.0f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float dc = (float)cell_col[i] - CENTER_COL;
		float dr = (float)cell_row[i] - CENTER_ROW;
		px_dist[i] = sqrtf(dc * dc + dr * dr);
		if (px_dist[i] > maxd) {
			maxd = px_dist[i];
		}
	}
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float n = (maxd > 0.0f) ? (px_dist[i] / maxd) : 0.0f;
		px_falloff[i] = 1.0f - GRAD_STRENGTH * n;   /* Mitte hell, aussen gedimmt */
	}
}

/* ---------- Onboard-LED Blink-Diagnose ---------- */
static void blink_status(int n, int on_ms, int off_ms)
{
	for (int i = 0; i < n; i++) {
		gpio_pin_set_dt(&status_led, 1);
		k_msleep(on_ms);
		gpio_pin_set_dt(&status_led, 0);
		k_msleep(off_ms);
	}
}

/* ---------- Boot-Selbsttest: bestaetigt Verkabelung/Reihenfolge/Anzahl ---------- */
static void self_test(void)
{
	uint8_t full = (uint8_t)(MAX_BRIGHT * 255.0f);

	memset(pixels, 0, sizeof(pixels));
	led_strip_update_rgb(strip, pixels, STRIP_NUM_PIXELS);
	k_msleep(150);

	/* heller roter Lauf U1 -> U34 (zeigt auch die Snake-Richtung) */
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		pixels[i].r = full;
		pixels[i].g = 0;
		pixels[i].b = 0;
		led_strip_update_rgb(strip, pixels, STRIP_NUM_PIXELS);
		k_msleep(30);
	}
	k_msleep(400);

	/* aus, dann weiter in den normalen Betrieb */
	memset(pixels, 0, sizeof(pixels));
	led_strip_update_rgb(strip, pixels, STRIP_NUM_PIXELS);
	k_msleep(200);
}

/* ---------- Render: ein Frame in den Strang ---------- */
static void render_beat(float phase)
{
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		/* Welle laeuft vom Kern nach aussen: aeussere Pixel leicht verzoegert */
		float t = phase - px_dist[i] * SPREAD_MS;
		set_red(i, envelope(t) * px_falloff[i]);
	}
	led_strip_update_rgb(strip, pixels, STRIP_NUM_PIXELS);
}

static void render_breathe(int64_t now)
{
	/* kein H10 / Dropout -> sanftes, dimmes Atmen statt Blinken */
	float ph = (float)(now % (int64_t)BREATHE_MS) / BREATHE_MS;   /* 0..1 */
	float b = (1.0f - cosf(ph * 2.0f * 3.14159265f)) * 0.5f * BREATHE_AMP;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		set_red(i, b * px_falloff[i]);
	}
	led_strip_update_rgb(strip, pixels, STRIP_NUM_PIXELS);
}

/* ---------- Main / Pulse-Engine Loop ---------- */
int main(void)
{
	LOG_INF("Heart.beat() startet");

	/* Diagnose-Code 1: Firmware laeuft -> 2x kurz blinken */
	if (gpio_is_ready_dt(&status_led)) {
		gpio_pin_configure_dt(&status_led, GPIO_OUTPUT_INACTIVE);
		blink_status(2, 80, 150);
	}

	if (!device_is_ready(strip)) {
		LOG_ERR("LED-Strang nicht bereit");
		/* Diagnose-Code FEHLER: Strip-Treiber init failed -> Dauer-Flackern */
		while (1) {
			blink_status(1, 60, 60);
		}
	}

	/* Diagnose-Code 2: Strip bereit -> 3x langsam blinken, dann Selbsttest */
	blink_status(3, 250, 250);

	geometry_init();

#if SELFTEST
	self_test();
#endif

	int err = bt_enable(NULL);
	if (err) {
		LOG_ERR("bt_enable %d", err);
		return 0;
	}

	bt_hrs_client_init(&hrs_c);
	scan_init();
	bt_scan_start(BT_SCAN_TYPE_SCAN_ACTIVE);
	LOG_INF("Scanne nach Polar H10... (Elektroden anfeuchten, Polar-App schliessen)");

	float    period = (float)DEFAULT_PERIOD_MS;
	float    phase  = 0.0f;
	int64_t  last_frame = k_uptime_get();

	while (1) {
		int64_t now = k_uptime_get();
		float dt = (float)(now - last_frame);
		last_frame = now;

		bool data = have_link && ((now - last_data_ms) < DATA_TIMEOUT_MS);

		if (data) {
			/* free-running Lub-dub: laeuft im aktuellen Takt weiter und
			 * uebernimmt die neueste RR-Periode jeweils am Schlag-Anfang */
			phase += dt;
			if (phase >= period) {
				phase -= period;
				period = (float)target_period_ms;
			}
			render_beat(phase);
			/* Onboard-LED als Lebenszeichen: blitzt im Herztakt mit */
			gpio_pin_set_dt(&status_led, envelope(phase) > 0.5f ? 1 : 0);
		} else {
			render_breathe(now);
			/* Onboard-LED 1 Hz: "Firmware laeuft, aber keine H10-Daten" */
			gpio_pin_set_dt(&status_led, ((now / 500) % 2) == 0 ? 1 : 0);
		}

		k_msleep(FRAME_MS);
	}
	return 0;
}
