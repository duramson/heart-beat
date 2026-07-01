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

/* --- Bring-up-Diagnose (nur mit -DHEART_DIAG) ---
 * Statt Zephyrs stillem Halt blinkt ein eigener Fatal-Handler den Absturz auf
 * die Onboard-LED: Attention-Burst -> STAGE (wie weit main kam) -> REASON+1.
 * STAGE(n) markiert fortlaufend, wie weit der Boot gekommen ist. */
#ifdef HEART_DIAG
#include <zephyr/fatal.h>
static volatile uint32_t g_diag_stage;
#define STAGE(n) do { g_diag_stage = (n); } while (0)
#else
#define STAGE(n) do { } while (0)
#endif

/* 0 = nur Kern (kein ws2812-Treiber). 1 = volle Optik auf den LED-Strang.
 * Von aussen ueberschreibbar (-DUSE_STRIP=0) fuer Bring-up-Bisektion. */
#ifndef USE_STRIP
#define USE_STRIP 1
#endif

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

#ifdef HEART_DIAG
/* Blinken OHNE Interrupts (Busy-Wait) -- laeuft auch im Fault-Kontext. */
static void diag_busy_blink(int n, uint32_t on_us, uint32_t off_us)
{
	for (int i = 0; i < n; i++) {
		gpio_pin_set_dt(&status_led, 1);
		k_busy_wait(on_us);
		gpio_pin_set_dt(&status_led, 0);
		k_busy_wait(off_us);
	}
}

/* Uebernimmt Zephyrs Fatal-Pfad: blinkt endlos, WIE WEIT main kam + REASON. */
void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
	ARG_UNUSED(esf);
	if (gpio_is_ready_dt(&status_led)) {
		gpio_pin_configure_dt(&status_led, GPIO_OUTPUT_INACTIVE);
	}
	for (;;) {
		/* Attention: 6 sehr schnelle Blinks */
		diag_busy_blink(6, 60000, 60000);
		k_busy_wait(800000);
		/* STAGE: erreichte Stufe (langsame Blinks) */
		diag_busy_blink((int)g_diag_stage, 300000, 300000);
		k_busy_wait(1400000);
		/* REASON+1 (mittlere Blinks): 1=CPU_EXC 2=SPURIOUS_IRQ 3=STACK 4=OOPS 5=PANIC */
		diag_busy_blink((int)reason + 1, 300000, 300000);
		k_busy_wait(2200000);
	}
}
#endif

int main(void)
{
	if (gpio_is_ready_dt(&status_led)) {
		gpio_pin_configure_dt(&status_led, GPIO_OUTPUT_INACTIVE);
	}

	STAGE(1);   /* main() erreicht */

#ifdef HEART_DIAG
	/* 1 langer Blink = "main() erreicht" (auch auf dem Crash-Boot sichtbar,
	 * bevor der Fatal-Handler ggf. uebernimmt). */
	gpio_pin_set_dt(&status_led, 1);
	k_msleep(600);
	gpio_pin_set_dt(&status_led, 0);
	k_msleep(400);
#endif

	blink_n(3, 120, 120);   /* "main() laeuft" */
	STAGE(2);               /* nach 3x blink */

#if USE_STRIP
	if (!device_is_ready(strip)) {
		/* LED-Strang nicht bereit -> schnelles Dauerflackern als Fehlersignal. */
		while (1) {
			blink_n(1, 60, 60);
		}
	}
#endif

	STAGE(3);   /* vor heart_init */
	heart_init((uint32_t)k_uptime_get() | 1u);
	STAGE(4);   /* nach heart_init */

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

#ifdef HEART_DIAG
		if (g_diag_stage < 6) STAGE(5);   /* vor erstem heart_tick */
#endif
		int frame_ms = heart_tick(&in, fb);
#ifdef HEART_DIAG
		if (g_diag_stage < 7) STAGE(6);   /* erster heart_tick OK */
#endif

#if USE_STRIP
		for (int i = 0; i < HEART_NUM_PIXELS; i++) {
			pixels[i].r = fb[i].r;
			pixels[i].g = fb[i].g;
			pixels[i].b = fb[i].b;
		}
		led_strip_update_rgb(strip, pixels, HEART_NUM_PIXELS);
#endif

		STAGE(7);   /* Schleife laeuft stabil */

		/* Status-LED ~2x/s toggeln -- beweist, dass die Schleife laeuft. */
		if (now - last_blink >= 250) {
			last_blink = now;
			gpio_pin_toggle_dt(&status_led);
		}

		k_msleep(frame_ms);
	}
	return 0;
}
