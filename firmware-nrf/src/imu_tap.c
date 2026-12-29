/*
 * imu_tap.c -- LSM6DS3TR-C Double-Tap -> "Animation ueberspringen".
 *
 * Der Sense hat den IMU an i2c0 (DT-Node lsm6ds3tr_c, Addr 0x6A), INT1 an
 * P0.11, Stromversorgung ueber den regulator-boot-on in der Board-DTS
 * (CONFIG_REGULATOR schaltet P1.08 beim Boot ein).
 *
 * Bewusst OHNE Zephyrs Sensor-Framework: die Double-Tap-Engine des Chips wird
 * direkt ueber ein paar Register konfiguriert (ST AN5130) und liefert einen
 * fertig entprellten Puls auf INT1 -- kein Polling, kein Sensor-Thread.
 * Erster Wurf: alle 3 Achsen aktiv (Schreibtisch-Test); am Koerper spaeter
 * ggf. auf Z-Achse + Schwelle tunen (siehe Memory nrf52840-sense-plan).
 *
 * Aktion pro Double-Tap: heart_set_mode(+1) + kurzes Status-LED-Flackern
 * (tap_feedback_until_ms) -- so ist der Tap auch ohne Gurt/Strang sichtbar.
 */
#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>

#include "imu_tap.h"

/* Ohne IMU im Devicetree (non-Sense-Target) wird das Modul zum No-Op. */
#if !DT_NODE_EXISTS(DT_NODELABEL(lsm6ds3tr_c))

int imu_tap_init(void)
{
	return -ENOTSUP;
}

int imu_read_accel(float *ax, float *ay, float *az)
{
	(void)ax; (void)ay; (void)az;
	return -ENOTSUP;
}

#else

#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/gpio.h>

#include "shared_state.h"
#include "heart_core.h"

/* ---------- LSM6DS3TR-C Register (ST AN5130, Double-Tap) ---------- */
#define REG_WHO_AM_I     0x0F
#define WHO_AM_I_VAL     0x6A
#define REG_CTRL1_XL     0x10
#define REG_OUTX_L_XL    0x28
#define REG_TAP_CFG      0x58
#define REG_TAP_THS_6D   0x59
#define REG_INT_DUR2     0x5A
#define REG_WAKE_UP_THS  0x5B
#define REG_MD1_CFG      0x5E

#define TAP_DEBOUNCE_MS  500   /* Doppel-Taps nicht schneller werten */
#define TAP_FEEDBACK_MS  400   /* Status-LED flackert so lange als Quittung */

static const struct i2c_dt_spec  imu     = I2C_DT_SPEC_GET(DT_NODELABEL(lsm6ds3tr_c));
static const struct gpio_dt_spec imu_irq = GPIO_DT_SPEC_GET(DT_NODELABEL(lsm6ds3tr_c), irq_gpios);

static struct gpio_callback irq_cb;
static int64_t last_tap_ms = -1;
static bool    imu_ready;   /* true nach erfolgreichem imu_tap_init */

/* +-2-g-Bereich (CTRL1_XL oben): 0,061 mg/LSB laut ST-Datenblatt */
#define ACCEL_LSB_G  0.000061f

int imu_read_accel(float *ax, float *ay, float *az)
{
	uint8_t raw[6];

	if (!imu_ready) {
		return -ENODEV;
	}
	int err = i2c_burst_read_dt(&imu, REG_OUTX_L_XL, raw, sizeof(raw));
	if (err) {
		return err;
	}
	*ax = (float)(int16_t)((raw[1] << 8) | raw[0]) * ACCEL_LSB_G;
	*ay = (float)(int16_t)((raw[3] << 8) | raw[2]) * ACCEL_LSB_G;
	*az = (float)(int16_t)((raw[5] << 8) | raw[4]) * ACCEL_LSB_G;
	return 0;
}

/* Tap-Aktion laeuft im Workqueue-Kontext (I2C/Modus-Wechsel nicht im ISR). */
static void tap_work_fn(struct k_work *work)
{
	int64_t now = now_ms();

	if (last_tap_ms >= 0 && (now - last_tap_ms) < TAP_DEBOUNCE_MS) {
		return;
	}
	last_tap_ms = now;

	heart_set_mode((heart_mode_current() + 1) % heart_mode_count());
	tap_feedback_until_ms = now + TAP_FEEDBACK_MS;
}
static K_WORK_DEFINE(tap_work, tap_work_fn);

static void on_int1(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	k_work_submit(&tap_work);
}

int imu_tap_init(void)
{
	int err;
	uint8_t who = 0;

	if (!i2c_is_ready_dt(&imu) || !gpio_is_ready_dt(&imu_irq)) {
		return -ENODEV;
	}

	err = i2c_reg_read_byte_dt(&imu, REG_WHO_AM_I, &who);
	if (err || who != WHO_AM_I_VAL) {
		return err ? err : -ENXIO;
	}

	/* Double-Tap-Engine (Werte aus ST AN5130, Kap. 5.5):
	 *   CTRL1_XL    0x60: Accel 416 Hz, +-2 g (Tap braucht >= 400 Hz)
	 *   TAP_CFG     0x8E: Interrupts an + Tap auf X/Y/Z
	 *   TAP_THS_6D  0x8C: Schwelle ~750 mg
	 *   INT_DUR2    0x7F: Duration/Quiet/Shock maximal tolerant
	 *   WAKE_UP_THS 0x80: Double-Tap-Modus (statt Single)
	 *   MD1_CFG     0x08: Double-Tap -> INT1 routen                   */
	static const uint8_t cfg[][2] = {
		{ REG_CTRL1_XL,    0x60 },
		{ REG_TAP_CFG,     0x8E },
		{ REG_TAP_THS_6D,  0x8C },
		{ REG_INT_DUR2,    0x7F },
		{ REG_WAKE_UP_THS, 0x80 },
		{ REG_MD1_CFG,     0x08 },
	};
	for (size_t i = 0; i < ARRAY_SIZE(cfg); i++) {
		err = i2c_reg_write_byte_dt(&imu, cfg[i][0], cfg[i][1]);
		if (err) {
			return err;
		}
	}

	/* INT1 (P0.11): steigende Flanke = Double-Tap erkannt */
	err = gpio_pin_configure_dt(&imu_irq, GPIO_INPUT);
	if (err) {
		return err;
	}
	err = gpio_pin_interrupt_configure_dt(&imu_irq, GPIO_INT_EDGE_TO_ACTIVE);
	if (err) {
		return err;
	}
	gpio_init_callback(&irq_cb, on_int1, BIT(imu_irq.pin));
	err = gpio_add_callback(imu_irq.port, &irq_cb);
	if (err) {
		return err;
	}
	imu_ready = true;   /* ab jetzt darf imu_read_accel pollen */
	return 0;
}

#endif /* DT_NODE_EXISTS(lsm6ds3tr_c) */
