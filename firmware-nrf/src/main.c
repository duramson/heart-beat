/*
 * main.c -- Zephyr-Plattform-Schale fuer den portablen heart_core (nRF52840).
 *
 * Spiegelbild von firmware-c6/main/effects.c, nur mit Zephyr-Mitteln:
 *   - LED-Ausgabe ueber den ws2812-SPI-Treiber (led_strip-API, app.overlay)
 *   - Zeit via k_uptime_get()
 *   - jeder Frame: heart_input_t fuellen -> heart_tick() -> Framebuffer schieben
 * heart_core.c ist WORTGLEICH der vom C6.
 *
 * KEIN USB-CDC: die Onboard-LED (led0 = P0.26, active-low) ist der Status-Kanal:
 *   3x Blinken beim Start     = main() erreicht, Kern-Init ok
 *   schnelles Dauerflackern   = LED-Strang nicht bereit (SPI/Overlay)
 *   ruhiger ~2 Hz-Takt        = Hauptschleife laeuft (Herz sollte leuchten)
 *   gar kein Blinken          = Crash vor main() (siehe NRF_BRINGUP.md: FPU!)
 *
 * BLE (HRS-Client) kommt als naechster Schritt.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>

#include "heart_core.h"

/* 0 = nur Kern (kein ws2812-Treiber). 1 = volle Optik auf den LED-Strang. */
#define USE_STRIP 1

static const struct gpio_dt_spec status_led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

#if USE_STRIP
#include <zephyr/drivers/led_strip.h>
static const struct device *const strip = DEVICE_DT_GET(DT_ALIAS(led_strip));
static struct led_rgb pixels[HEART_NUM_PIXELS];
#endif

static rgb_t fb[HEART_NUM_PIXELS];

static void blink_n(int n, int on_ms, int off_ms)
{
	for (int i = 0; i < n; i++) {
		gpio_pin_set_dt(&status_led, 1);
		k_msleep(on_ms);
		gpio_pin_set_dt(&status_led, 0);
		k_msleep(off_ms);
	}
}

int main(void)
{
	if (gpio_is_ready_dt(&status_led)) {
		gpio_pin_configure_dt(&status_led, GPIO_OUTPUT_INACTIVE);
	}
	blink_n(3, 120, 120);   /* "main() laeuft" */

#if USE_STRIP
	if (!device_is_ready(strip)) {
		/* LED-Strang nicht bereit -> schnelles Dauerflackern als Fehlersignal. */
		while (1) {
			blink_n(1, 60, 60);
		}
	}
#endif

	heart_init((uint32_t)k_uptime_get() | 1u);

	int64_t last = k_uptime_get();
	int64_t last_blink = last;

	while (1) {
		int64_t now = k_uptime_get();
		heart_input_t in = {
			.now_ms            = now,
			.dt_ms             = (float)(now - last),
			.have_link         = false,   /* noch kein BLE -> Default-Optik */
			.data              = false,
			.target_period_ms  = 1000,
			.t_connected_ms    = 0,
			.t_disconnected_ms = 0,
		};
		last = now;

		int frame_ms = heart_tick(&in, fb);

#if USE_STRIP
		for (int i = 0; i < HEART_NUM_PIXELS; i++) {
			pixels[i].r = fb[i].r;
			pixels[i].g = fb[i].g;
			pixels[i].b = fb[i].b;
		}
		led_strip_update_rgb(strip, pixels, HEART_NUM_PIXELS);
#endif

		/* Status-LED ~2x/s toggeln -- beweist, dass die Schleife laeuft. */
		if (now - last_blink >= 250) {
			last_blink = now;
			gpio_pin_toggle_dt(&status_led);
		}

		k_msleep(frame_ms);
	}
	return 0;
}
