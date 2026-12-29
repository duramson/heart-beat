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
 *   gar kein Blinken          = App bootet nicht (siehe NRF_BRINGUP.md --
 *                               erst pruefen, ob das Image WIRKLICH im Flash
 *                               liegt: scripts/readback-verify.sh!)
 *
 * BLE (HRS-Client) kommt als naechster Schritt.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>

#include "heart_core.h"
#include "shared_state.h"
#include "ble_hrs.h"
#include "imu_tap.h"

#define DATA_TIMEOUT_MS 3000   /* danach gelten HR-Daten als "weg" (wie C6) */

/* --- Bring-up-Diagnose (nur mit -DHEART_DIAG) ---
 * Statt Zephyrs stillem Halt blinkt ein eigener Fatal-Handler den Absturz auf
 * die Onboard-LED: Attention-Burst -> STAGE (wie weit main kam) -> REASON+1.
 * STAGE(n) markiert fortlaufend, wie weit der Boot gekommen ist. */
#ifdef HEART_DIAG
#include <zephyr/fatal.h>
#include <zephyr/init.h>
static volatile uint32_t g_diag_stage;
#define STAGE(n) do { g_diag_stage = (n); } while (0)

/* Fruehestmoeglicher Boot-Marker: SYS_INIT(EARLY) laeuft direkt nach dem
 * C-Runtime-Init (bss/data/FPU), VOR allen Treibern und dem Kernel. Rohe
 * P0-Register (kein GPIO-Treiber), Busy-Spin statt Timer (laeuft noch nicht).
 * 4 sehr kurze Flicker auf led0 = P0.26 (active low) = "prep_c ueberlebt". */
#define DIAG_P0_OUTSET (*(volatile uint32_t *)0x50000508UL)
#define DIAG_P0_OUTCLR (*(volatile uint32_t *)0x5000050CUL)
#define DIAG_P0_DIRSET (*(volatile uint32_t *)0x50000518UL)
#define DIAG_LED_BIT   (1u << 26)

static void diag_spin(volatile uint32_t n)
{
	while (n--) {
		__asm__ volatile ("");
	}
}

static int diag_early_marker(void)
{
	DIAG_P0_DIRSET = DIAG_LED_BIT;
	for (int i = 0; i < 4; i++) {
		DIAG_P0_OUTCLR = DIAG_LED_BIT;   /* an  */
		diag_spin(600000);
		DIAG_P0_OUTSET = DIAG_LED_BIT;   /* aus */
		diag_spin(600000);
	}
	return 0;
}
SYS_INIT(diag_early_marker, EARLY, 0);
#else
#define STAGE(n) do { } while (0)
#endif

/* HEART_LINK_ONLY: heart_core wird gelinkt (Symbole referenziert), aber NIE
 * aufgerufen -- trennt Link-Effekt (Image-Groesse/Layout) von Laufzeit-Effekt.
 * Build: west build ... -- -DCMAKE_C_FLAGS=-DHEART_LINK_ONLY */
#ifdef HEART_LINK_ONLY
__attribute__((used)) static void *volatile g_keep_core[] = {
	(void *)&heart_init, (void *)&heart_tick,
};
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

#ifdef HEART_LINK_ONLY
	/* heart_core ist im Image, wird aber nie angefasst: nur 2-Hz-Puls auf
	 * der Status-LED. Lebt die LED -> Link-Effekt entkraeftet.
	 * (volatile-Read verhindert, dass --gc-sections den Kern doch entfernt) */
	while (1) {
		if (g_keep_core[0] == (void *)main) {
			break;   /* nie wahr */
		}
		gpio_pin_toggle_dt(&status_led);
		k_msleep(250);
	}
#endif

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

	/* BLE-Central starten (scannt nach dem H10, schreibt shared_state).
	 * Fehler = 5x schnelles Blinken, dann weiter ohne BLE (Default-Optik). */
	if (ble_central_start() != 0) {
		blink_n(5, 60, 60);
	}

	/* IMU (nur Sense): Double-Tap = naechster Modus, Accel-Polling fuettert
	 * die IMU-Effekte. Fehler = 2x langes Blinken, weiter ohne IMU. */
	bool imu_ok = (imu_tap_init() == 0);
	if (!imu_ok) {
		blink_n(2, 500, 250);
	}

	int64_t last = k_uptime_get();
	int64_t last_blink = last;

	while (1) {
		int64_t now = k_uptime_get();

		/* Accel fuer Liquid/Sparkle. Achsen-Mapping Board -> Herz
		 * (+x = rechts, +y = unten): erster Wurf fuer "XIAO flach hinter
		 * dem Herz, USB-Buchse zeigt nach unten" -- Vorzeichen am fertig
		 * montierten Anhaenger pruefen und ggf. hier drehen. */
		float ax = 0.0f, ay = 0.0f, az = 0.0f;
		bool have_imu = imu_ok && (imu_read_accel(&ax, &ay, &az) == 0);

		heart_input_t in = {
			.now_ms            = now,
			.dt_ms             = (float)(now - last),
			.have_link         = have_link,
			.data              = have_link &&
					     ((now - last_data_ms) < DATA_TIMEOUT_MS),
			.target_period_ms  = target_period_ms,
			.t_connected_ms    = t_connected_ms,
			.t_disconnected_ms = t_disconnected_ms,
			.have_imu          = have_imu,
			.accel_x           = ax,
			.accel_y           = ay,
			.accel_z           = az,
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

		/* Status-LED: kurzes Flackern als Double-Tap-Quittung, sonst
		 * ruhiger ~2-Hz-Takt -- beweist, dass die Schleife laeuft. */
		if (now < tap_feedback_until_ms) {
			gpio_pin_toggle_dt(&status_led);
		} else if (now - last_blink >= 250) {
			last_blink = now;
			gpio_pin_toggle_dt(&status_led);
		}

		k_msleep(frame_ms);
	}
	return 0;
}
