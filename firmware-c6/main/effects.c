/*
 * effects.c -- ESP-IDF Plattform-Schale fuer den portablen heart_core.
 *
 * Hier lebt nur das Plattform-Spezifische: LED-Ausgabe ueber das RMT-Peripheral
 * (espressif/led_strip) und der FreeRTOS-Display-Task. Die gesamte Optik
 * (Puls-Engine, Effekte, Status-Anzeigen) steckt framework-frei in heart_core.c
 * -- so teilen sich ESP-IDF und (spaeter) nRF52840/Zephyr denselben Kern.
 *
 * Ablauf pro Frame: shared_state + Uhr -> heart_input_t -> heart_tick() fuellt
 * einen rgb_t-Framebuffer -> hier auf den SK6812-Strang schieben.
 *
 * Datenpin D0 = GPIO0; der AHCT1G125 auf der Platine liftet 3,3 V -> 5 V.
 */
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_strip.h"

#include "effects.h"
#include "shared_state.h"
#include "heart_core.h"

static const char *TAG = "display";

/* ---------- Ausgabe: SK6812-Strang ---------- */
#define DATA_GPIO          0      /* D0 = GPIO0 auf dem XIAO ESP32-C6 */
#define DATA_TIMEOUT_MS    3000   /* danach gelten HR-Daten als "weg"  */

static led_strip_handle_t strip;

static void strip_init(void)
{
	led_strip_config_t cfg = {
		.strip_gpio_num = DATA_GPIO,
		.max_leds = HEART_NUM_PIXELS,
		.led_model = LED_MODEL_SK6812,
		.led_pixel_format = LED_PIXEL_FORMAT_GRB,   /* SK6812 = GRB */
		.flags.invert_out = false,
	};
	led_strip_rmt_config_t rmt = {
		.clk_src = RMT_CLK_SRC_DEFAULT,
		.resolution_hz = 10 * 1000 * 1000,   /* 10 MHz */
		.flags.with_dma = false,
	};
	ESP_ERROR_CHECK(led_strip_new_rmt_device(&cfg, &rmt, &strip));
	led_strip_clear(strip);
}

/* Boot-Selbsttest: heller roter Lauf U1->U34 (zeigt Verkabelung/Reihenfolge) */
static void self_test(void)
{
	led_strip_clear(strip);
	for (int i = 0; i < HEART_NUM_PIXELS; i++) {
		led_strip_set_pixel(strip, i, 200, 0, 0);
		led_strip_refresh(strip);
		vTaskDelay(pdMS_TO_TICKS(30));
	}
	vTaskDelay(pdMS_TO_TICKS(400));
	led_strip_clear(strip);
	vTaskDelay(pdMS_TO_TICKS(200));
}

/* Framebuffer auf den Strang schieben. */
static void strip_push(const rgb_t *fb)
{
	for (int i = 0; i < HEART_NUM_PIXELS; i++) {
		led_strip_set_pixel(strip, i, fb[i].r, fb[i].g, fb[i].b);
	}
	led_strip_refresh(strip);
}

/* ---------- Display-Task: Kern rendern lassen, Ergebnis ausgeben ---------- */
void display_task(void *arg)
{
	strip_init();
	self_test();
	heart_init((uint32_t)now_ms() | 1u);
	ESP_LOGI(TAG, "Display-Task laeuft (%d Modi)", heart_mode_count());

	rgb_t   fb[HEART_NUM_PIXELS];
	int64_t last = now_ms();

	while (1) {
		int64_t now = now_ms();
		heart_input_t in = {
			.now_ms           = now,
			.dt_ms            = (float)(now - last),
			.have_link        = have_link,
			.data             = have_link && ((now - last_data_ms) < DATA_TIMEOUT_MS),
			.target_period_ms = target_period_ms,
			.t_connected_ms   = t_connected_ms,
			.t_disconnected_ms = t_disconnected_ms,
			.have_imu         = false,   /* kein IMU auf dem C6-Board */
		};
		last = now;

		int frame_ms = heart_tick(&in, fb);
		strip_push(fb);
		vTaskDelay(pdMS_TO_TICKS(frame_ms));
	}
}

/* ---------- Modus-Registry (leitet ans Web-Portal weiter an den Kern) ---------- */
int display_mode_count(void)            { return heart_mode_count(); }
const char *display_mode_name(int mode) { return heart_mode_name(mode); }
void display_set_mode(int mode)         { heart_set_mode(mode); }
int display_mode_current(void)          { return heart_mode_current(); }
