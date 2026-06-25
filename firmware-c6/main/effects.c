/*
 * effects.c -- Display-Haelfte: Puls-Engine + Effekt-Modi + Status-Anzeigen.
 *
 * Ausgabestufe: 34x SK6812 (GRB) als gefuelltes Pixel-Herz, getrieben ueber
 * das RMT-Peripheral (espressif/led_strip). Datenpin D0 = GPIO0; der AHCT1G125
 * auf der Platine liftet 3,3 V -> 5 V.
 *
 * Der Display-Task liest den Puls-/Verbindungs-Status aus shared_state und
 * waehlt daraus Effekt oder Status-Overlay. Neuen Modus hinzufuegen:
 * Enum-Eintrag + render_*-Funktion + eine Zeile in modes[].
 */
#include <math.h>

#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_strip.h"

#include "effects.h"
#include "shared_state.h"

static const char *TAG = "display";

/* ---------- Timing ---------- */
#define DATA_TIMEOUT_MS    3000
#define FRAME_MS              8     /* ~120 fps (Effekte/Status, fluessig)   */
#define IDLE_FRAME_MS        33     /* ~30 fps im Tiefen-Idle (Atmen) -> spart CPU */

/* Auto-Cycle: zum Testen alle 30 s den Modus wechseln (spaeter Web-Portal). */
#define AUTOCYCLE      1
#define AUTOCYCLE_MS   30000

/* ---------- Ausgabe: SK6812-Strang ---------- */
#define DATA_GPIO            0      /* D0 = GPIO0 auf dem XIAO ESP32-C6 */
#define STRIP_NUM_PIXELS    34
#define MAX_BRIGHT        0.85f
#define GAMMA              2.2f
#define GRAD_STRENGTH      0.55f
#define SPREAD_MS          12.0f
#define BREATHE_MS       4000.0f
#define BREATHE_AMP        0.45f   /* gedrosselt: Idle-LEDs dominieren den Verbrauch */
#define WARM_TINT          0.12f   /* Gruen-Anteil im "warmen Rot" der Schlag-Effekte */

#define PI_F          3.14159265f
#define TWO_PI_F      (2.0f * PI_F)
#define RAD2DEG          57.2958f  /* 180/pi: Bogenmass -> Grad */

/* ---------- Status-Anzeige (Verbindungs-Lifecycle) ---------- */
#define CHECK_MS       1200   /* gruener Haken nach Connect        */
#define CHECK_DRAW_MS   600   /* Zeichendauer des Hakens           */
#define X_MS           2000   /* rotes X nach Disconnect           */
#define SPINNER_MS    15000   /* gelber Such-Spinner, danach X+Default */
#define XFAIL_BLINKS      3   /* Scan erfolglos: X blinkt so oft   */
#define XFAIL_BLINK_MS  800   /* ein Blink-Zyklus (an+aus), langsam */
#define XFAIL_MS  (XFAIL_BLINKS * XFAIL_BLINK_MS) /* X "erfolglos" gesamt */

/* ---------- Puls-Modi: Hüllkurven-Parameter (ms / Amplitude) ----------
 * Kleinere tau = schnellerer Abfall = schaerferer, kuerzerer Schlag, damit
 * bei hohem Puls eine klare Dunkelpause bleibt (statt "Dauerlicht").       */
typedef enum {
	MODE_SINGLE = 0,  /* ein einzelner, weicher Schlag (kein Dub)  */
	MODE_LUBDUB,      /* klassischer Lub-dub Doppelschlag           */
	MODE_RIPPLE,      /* heller Ring laeuft vom Kern nach aussen    */
	MODE_FILL,        /* Herz fuellt sich pro Schlag von unten      */
	MODE_SPARKLE,     /* zufaellige warme Funken auf jeden Schlag   */
	MODE_COMET,       /* Punkt rast pro Schlag U1->U34 mit Schweif  */
	MODE_EMBER,       /* ruhiges Glimmen, flammt im Takt auf        */
	MODE_RING,        /* nur der aeussere Rand schlaegt             */
	MODE_OUTLINE,     /* Rand weiss, Herz innen rot                 */
	MODE_ZELDA,       /* halbes Herz rot (Zelda-Leben)              */
	MODE_RAINBOW,     /* scrollender Regenbogen, pulst im Takt      */
	MODE_PLASMA,      /* psychedelisches Farb-Plasma                */
	MODE_CONCENTRIC,  /* konzentrische Regenbogen-Ringe            */
	MODE_SPIN,        /* rotierendes Farbrad um die Mitte           */
	MODE_STROBE,      /* Techno-Strobe: jeder Schlag neue Farbe     */
	MODE_COUNT
} pulse_mode_t;

typedef struct {
	float lub_tau;     /* "lub" Breite                */
	float dub_offset;  /* Abstand bis zum "dub"       */
	float dub_tau;     /* "dub" Breite                */
	float dub_amp;     /* "dub" Amplitude             */
	float baseline;    /* Grundgluehen zwischen Schlaegen */
} pulse_params_t;

static const pulse_params_t mode_params[MODE_COUNT] = {
	/*               lub_tau  dub_off  dub_tau  dub_amp  baseline */
	[MODE_SINGLE] = {  42.0f,    0.0f,    1.0f,   0.0f,   0.03f }, /* dub_amp=0 -> kein Dub */
	[MODE_LUBDUB] = {  55.0f,  210.0f,   45.0f,   0.5f,   0.04f }, /* klassisch */
};

/* Aktiver Modus (per Auto-Cycle / spaeter Web umschaltbar) */
static volatile pulse_mode_t pulse_mode = MODE_SINGLE;

static led_strip_handle_t strip;

/* Grid-Koordinaten (col,row) je Strip-Index. Mitte = (4,3).
 * WICHTIG: Der Strang ist KEINE Snake — jede Reihe beginnt wieder links
 * (progressiver L->R-Scan, Reihe fuer Reihe von oben nach unten).        */
static const uint8_t cell_col[STRIP_NUM_PIXELS] = {
	2,3,5,6,            /* Reihe 0 */
	1,2,3,4,5,6,7,      /* Reihe 1 */
	1,2,3,4,5,6,7,      /* Reihe 2 */
	1,2,3,4,5,6,7,      /* Reihe 3 */
	2,3,4,5,6,          /* Reihe 4 */
	3,4,5,              /* Reihe 5 */
	4                   /* Reihe 6 */
};
static const uint8_t cell_row[STRIP_NUM_PIXELS] = {
	0,0,0,0,
	1,1,1,1,1,1,1,
	2,2,2,2,2,2,2,
	3,3,3,3,3,3,3,
	4,4,4,4,4,
	5,5,5,
	6
};
#define CENTER_COL 4.0f
#define CENTER_ROW 3.0f
static float px_dist[STRIP_NUM_PIXELS];
static float px_falloff[STRIP_NUM_PIXELS];
static float g_maxdist;     /* groesster Abstand zur Mitte (fuer Ripple) */
static float g_maxrow;      /* unterste Reihe (fuer Fill)                */
static bool  px_rim[STRIP_NUM_PIXELS];   /* true = aeusserer Rand des Herzens */
static float px_angle[STRIP_NUM_PIXELS]; /* Winkel zur Mitte (fuer Farbrad)   */
static bool  px_is_x[STRIP_NUM_PIXELS];  /* true = Pixel gehoert zum X-Kreuz   */

/* ---------- Pulse-Engine ---------- */
static inline float alpha_pulse(float dt, float tau)
{
	if (dt < 0.0f) {
		return 0.0f;
	}
	float x = dt / tau;
	return x * expf(1.0f - x);
}

static float envelope_p(float t_ms, const pulse_params_t *p)
{
	float e = p->baseline
	        + 1.0f       * alpha_pulse(t_ms, p->lub_tau)
	        + p->dub_amp * alpha_pulse(t_ms - p->dub_offset, p->dub_tau);
	return (e > 1.0f) ? 1.0f : e;
}

/* ---------- Farb-Helfer: Gamma + Cap, RGB setzen, HSV ---------- */
static inline uint8_t gamma_cap(float v)
{
	if (v < 0.0f) {
		v = 0.0f;
	} else if (v > 1.0f) {
		v = 1.0f;
	}
	return (uint8_t)(powf(v, GAMMA) * MAX_BRIGHT * 255.0f + 0.5f);
}

static inline void set_rgb(int i, float r, float g, float b)
{
	led_strip_set_pixel(strip, i, gamma_cap(r), gamma_cap(g), gamma_cap(b));
}

/* h in Grad (0..360), s/v 0..1 -> r/g/b 0..1 */
static void hsv2rgb(float h, float s, float v, float *r, float *g, float *b)
{
	h = fmodf(h, 360.0f);
	if (h < 0.0f) {
		h += 360.0f;
	}
	float c = v * s;
	float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
	float m = v - c;
	float rr, gg, bb;
	if (h < 60.0f)       { rr = c; gg = x; bb = 0; }
	else if (h < 120.0f) { rr = x; gg = c; bb = 0; }
	else if (h < 180.0f) { rr = 0; gg = c; bb = x; }
	else if (h < 240.0f) { rr = 0; gg = x; bb = c; }
	else if (h < 300.0f) { rr = x; gg = 0; bb = c; }
	else                 { rr = c; gg = 0; bb = x; }
	*r = rr + m; *g = gg + m; *b = bb + m;
}

/* HSV direkt in den Strang (spart das r/g/b-Zwischenpaar in fast jedem Modus) */
static inline void set_hsv(int i, float h, float s, float v)
{
	float r, g, b;
	hsv2rgb(h, s, v, &r, &g, &b);
	set_rgb(i, r, g, b);
}

/* Gauss-Glocke um 0 mit Breite sigma (fuer Ring/Schweif/Haken) */
static inline float gauss(float d, float sigma)
{
	return expf(-(d * d) / (2.0f * sigma * sigma));
}

/* Generischer Einzelschlag (SINGLE-Huellkurve) -- Helligkeits-Puls fuer die
 * Farb-Effekte, die selbst keine eigene Schlag-Form brauchen. */
static inline float beat_env(float phase)
{
	return envelope_p(phase, &mode_params[MODE_SINGLE]);
}

/* ---------- LED-Geometrie + Init ---------- */
static void geometry_init(void)
{
	float maxd = 0.0f, maxr = 0.0f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float dc = (float)cell_col[i] - CENTER_COL;
		float dr = (float)cell_row[i] - CENTER_ROW;
		px_dist[i] = sqrtf(dc * dc + dr * dr);
		px_angle[i] = atan2f(dr, dc);
		if (px_dist[i] > maxd) {
			maxd = px_dist[i];
		}
		if ((float)cell_row[i] > maxr) {
			maxr = (float)cell_row[i];
		}
	}
	g_maxdist = maxd;
	g_maxrow  = maxr;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float n = (maxd > 0.0f) ? (px_dist[i] / maxd) : 0.0f;
		px_falloff[i] = 1.0f - GRAD_STRENGTH * n;
	}

	/* X-Kreuz: zwei Diagonalen durch U15 (Mitte), per U-Nummer vorgegeben.
	 *   '\' U1,7,15,23,30   '/' U4,9,15,21,26   -> 0-basierte Indizes (U-1) */
	static const uint8_t x_idx[] = { 0, 6, 14, 22, 29, 3, 8, 20, 25 };
	for (size_t k = 0; k < sizeof(x_idx); k++) {
		px_is_x[x_idx[k]] = true;
	}

	/* Rand-Erkennung: Belegungsraster aufbauen, dann ist ein Pixel "innen"
	 * nur, wenn alle 4 direkten Nachbarn auch zum Herz gehoeren; sonst Rand. */
	bool occ[7][9] = { 0 };   /* [row 0..6][col 0..8] */
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		occ[cell_row[i]][cell_col[i]] = true;
	}
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		int c = cell_col[i], r = cell_row[i];
		bool up    = (r - 1 >= 0) && occ[r - 1][c];
		bool down  = (r + 1 <= 6) && occ[r + 1][c];
		bool left  = (c - 1 >= 0) && occ[r][c - 1];
		bool right = (c + 1 <= 8) && occ[r][c + 1];
		px_rim[i] = !(up && down && left && right);
	}
}

static void strip_init(void)
{
	led_strip_config_t cfg = {
		.strip_gpio_num = DATA_GPIO,
		.max_leds = STRIP_NUM_PIXELS,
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

/* ---------- Boot-Selbsttest: heller roter Lauf U1->U34 ---------- */
static void self_test(void)
{
	uint8_t full = (uint8_t)(MAX_BRIGHT * 255.0f);
	led_strip_clear(strip);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		led_strip_set_pixel(strip, i, full, 0, 0);
		led_strip_refresh(strip);
		vTaskDelay(pdMS_TO_TICKS(30));
	}
	vTaskDelay(pdMS_TO_TICKS(400));
	led_strip_clear(strip);
	vTaskDelay(pdMS_TO_TICKS(200));
}

/* ============ Effekt-Modi (rendern in den Strang) ============
 * Einheitliche Signatur render_fn_t -> table-driven Dispatch (siehe modes[]).
 * Neuen Modus = Enum-Eintrag + render_*-Funktion + eine Zeile in modes[].   */
typedef struct {
	float   phase;      /* Position im aktuellen Schlag (ms)        */
	float   period;     /* Laenge des aktuellen Schlags (ms)        */
	int64_t now;        /* now_ms() dieses Frames                   */
	bool    new_beat;   /* true im ersten Frame eines neuen Schlags */
} render_ctx_t;
typedef void (*render_fn_t)(const render_ctx_t *c);

/* SINGLE/LUBDUB: Helligkeit folgt der Huellkurve, leicht warmes Rot */
static void render_pulse(const render_ctx_t *c)
{
	const pulse_params_t *p = &mode_params[pulse_mode];
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float t = c->phase - px_dist[i] * SPREAD_MS;
		float e = envelope_p(t, p) * px_falloff[i];
		set_rgb(i, e, e * WARM_TINT, 0.0f);
	}
}

/* RIPPLE: heller Ring laeuft pro Schlag vom Kern nach aussen */
static void render_ripple(const render_ctx_t *c)
{
	float f = (c->period > 0.0f) ? c->phase / c->period : 0.0f;
	float radius = f * (g_maxdist + 1.2f);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float ring = gauss(px_dist[i] - radius, 0.9f);
		float core = ring * ring;
		float e = ring * (1.0f - f * 0.3f);
		set_rgb(i, e, core * 0.6f, core * 0.4f);   /* rotes Band, weiss-heisser Kern */
	}
}

/* FILL: Herz fuellt sich pro Schlag von unten nach oben, Farbverlauf */
static void render_fill(const render_ctx_t *c)
{
	float f = (c->period > 0.0f) ? c->phase / c->period : 0.0f;
	float fillf = (f < 0.6f) ? (f / 0.6f) : 1.0f;
	float fade  = (f < 0.6f) ? 1.0f : (1.0f - (f - 0.6f) / 0.4f);
	float front = g_maxrow * (1.0f - fillf);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float rr = (float)cell_row[i];
		float lit;
		if (rr >= front) {
			lit = 1.0f;
		} else {
			float dd = front - rr;
			lit = expf(-dd * dd * 1.5f);       /* weiche Kante */
		}
		float e = lit * fade;
		float hue = (1.0f - rr / g_maxrow) * 40.0f;  /* unten rot -> oben orange */
		set_hsv(i, hue, 1.0f, e);
	}
}

/* SPARKLE: zufaellige warme Funken auf jeden Schlag, ueber dunkelrotem Grund */
static void render_sparkle(const render_ctx_t *c)
{
	static float spark[STRIP_NUM_PIXELS];
	if (c->new_beat) {
		int count = 6 + (esp_random() % 6);
		for (int k = 0; k < count; k++) {
			spark[esp_random() % STRIP_NUM_PIXELS] = 1.0f;
		}
	}
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		spark[i] *= 0.93f;
		float s = spark[i];
		set_rgb(i, 0.05f + s, s * 0.8f, s * 0.5f);
	}
}

/* COMET: heller Punkt rast pro Schlag einmal U1->U34 mit Schweif */
static void render_comet(const render_ctx_t *c)
{
	float f = (c->period > 0.0f) ? c->phase / c->period : 0.0f;
	float pos = f * (float)(STRIP_NUM_PIXELS - 1);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float d = pos - (float)i;
		float e = (d >= 0.0f) ? gauss(d, 3.0f)    /* Schweif hinterher */
		                      : gauss(d, 0.6f);   /* scharfe Spitze    */
		float head = gauss(d, 0.8f);
		float r, g, b;
		hsv2rgb(18.0f, 1.0f, e, &r, &g, &b);               /* orange-roter Schweif */
		set_rgb(i, r + head, g + head * 0.9f, b + head * 0.7f); /* weisser Kopf */
	}
}

/* EMBER: ruhiges Glimmen mit Flackern, flammt im Takt auf */
static void render_ember(const render_ctx_t *c)
{
	float flare = beat_env(c->phase);
	float t = (float)c->now * 0.001f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float flick = 0.6f + 0.4f * sinf(t * 2.3f + i * 1.7f)
		                   + 0.2f * sinf(t * 5.1f + i * 0.9f);
		if (flick < 0.0f) flick = 0.0f;
		if (flick > 1.0f) flick = 1.0f;
		float e = 0.12f * flick + flare * 0.8f * px_falloff[i];
		float hue = 8.0f + e * 22.0f;       /* tiefrot -> orange im Peak */
		set_hsv(i, hue, 1.0f, e);
	}
}

/* RING: nur der aeussere Rand schlaegt (rot), innen dunkel */
static void render_ring(const render_ctx_t *c)
{
	float e = beat_env(c->phase);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		if (px_rim[i]) {
			set_rgb(i, e, e * WARM_TINT, 0.0f);
		} else {
			set_rgb(i, 0.0f, 0.0f, 0.0f);
		}
	}
}

/* OUTLINE: Rand weiss (schlaegt leicht mit), Herz innen rot (schlaegt) */
static void render_outline(const render_ctx_t *c)
{
	float e = beat_env(c->phase);
	float wr = 0.30f + e * 0.50f;     /* weisser Rand, lebt im Takt */
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		if (px_rim[i]) {
			set_rgb(i, wr, wr, wr);
		} else {
			set_rgb(i, e, e * 0.10f, 0.0f);
		}
	}
}

/* ZELDA: linke Haelfte volles rotes Herz (schlaegt), rechte Haelfte leerer
 * Container (nur schwacher Rand) -- wie ein halbes Leben in Zelda. */
static void render_zelda(const render_ctx_t *c)
{
	float e = beat_env(c->phase);
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		if ((float)cell_col[i] <= CENTER_COL) {
			float v = 0.25f + e * 0.75f;          /* gefuellte Haelfte, schlaegt */
			set_rgb(i, v, v * 0.10f, 0.0f);
		} else if (px_rim[i]) {
			set_rgb(i, 0.06f, 0.0f, 0.0f);        /* leere Haelfte: schwacher Umriss */
		} else {
			set_rgb(i, 0.0f, 0.0f, 0.0f);
		}
	}
}

/* RAINBOW: diagonaler Regenbogen, scrollt, Helligkeit pulst im Takt */
static void render_rainbow(const render_ctx_t *c)
{
	float v = 0.35f + 0.65f * beat_env(c->phase);
	float t = (float)c->now * 0.10f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float hue = t + cell_col[i] * 22.0f + cell_row[i] * 16.0f;
		set_hsv(i, hue, 1.0f, v * px_falloff[i]);
	}
}

/* PLASMA: psychedelisches Farb-Plasma aus ueberlagerten Sinuswellen */
static void render_plasma(const render_ctx_t *c)
{
	float v = 0.5f + 0.5f * beat_env(c->phase);
	float t = (float)c->now * 0.001f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float x = (float)cell_col[i], y = (float)cell_row[i];
		float p = sinf(x * 0.7f + t * 1.3f)
		        + sinf(y * 0.8f - t * 1.1f)
		        + sinf((x + y) * 0.5f + t * 1.7f);
		float hue = (p + 3.0f) * 60.0f + t * 30.0f;
		set_hsv(i, hue, 1.0f, v * px_falloff[i]);
	}
}

/* CONCENTRIC: konzentrische Regenbogen-Ringe, wandern, pulsen im Takt */
static void render_concentric(const render_ctx_t *c)
{
	float v = 0.40f + 0.60f * beat_env(c->phase);
	float t = (float)c->now * 0.12f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float hue = px_dist[i] * 55.0f - t;
		set_hsv(i, hue, 1.0f, v * px_falloff[i]);
	}
}

/* SPIN: rotierendes Farbrad um die Mitte, Helligkeit pulst im Takt */
static void render_spin(const render_ctx_t *c)
{
	float v = 0.40f + 0.60f * beat_env(c->phase);
	float t = (float)c->now * 0.15f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float hue = px_angle[i] * RAD2DEG + t;   /* rad -> deg + Drehung */
		set_hsv(i, hue, 1.0f, v * px_falloff[i]);
	}
}

/* STROBE: Techno-Strobe -- jeder Schlag zuendet das ganze Herz in neuer Farbe */
static void render_strobe(const render_ctx_t *c)
{
	static float hue = 0.0f, b = 0.0f;
	if (c->new_beat) {
		hue = (float)(esp_random() % 360);
		b = 1.0f;
	}
	b *= 0.86f;
	float r, g, bl;
	hsv2rgb(hue, 1.0f, b, &r, &g, &bl);            /* einmal pro Frame, ganzes Herz */
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		set_rgb(i, r, g, bl);
	}
}

/* ---------- Modus-Tabelle: Name (fuers Web-Portal) + Render-Funktion ----------
 * Index = pulse_mode_t. Eine Zeile pro Modus; das Web-Portal kann die Liste
 * (Name + MODE_COUNT) direkt hieraus aufbauen.                              */
typedef struct {
	const char  *name;
	render_fn_t  render;
} mode_info_t;

static const mode_info_t modes[MODE_COUNT] = {
	[MODE_SINGLE]     = { "Single",     render_pulse },
	[MODE_LUBDUB]     = { "Lub-Dub",    render_pulse },
	[MODE_RIPPLE]     = { "Ripple",     render_ripple },
	[MODE_FILL]       = { "Fill",       render_fill },
	[MODE_SPARKLE]    = { "Sparkle",    render_sparkle },
	[MODE_COMET]      = { "Comet",      render_comet },
	[MODE_EMBER]      = { "Ember",      render_ember },
	[MODE_RING]       = { "Ring",       render_ring },
	[MODE_OUTLINE]    = { "Outline",    render_outline },
	[MODE_ZELDA]      = { "Zelda",      render_zelda },
	[MODE_RAINBOW]    = { "Rainbow",    render_rainbow },
	[MODE_PLASMA]     = { "Plasma",     render_plasma },
	[MODE_CONCENTRIC] = { "Concentric", render_concentric },
	[MODE_SPIN]       = { "Spin",       render_spin },
	[MODE_STROBE]     = { "Strobe",     render_strobe },
};

/* ============ Status-Anzeigen (Verbindungs-Lifecycle) ============ */

/* Default ohne Daten: sanftes rotes Atmen (auch ohne Gurt nutzbar) */
static void render_breathe(int64_t now)
{
	float ph = (float)(now % (int64_t)BREATHE_MS) / BREATHE_MS;
	float b = (1.0f - cosf(ph * TWO_PI_F)) * 0.5f * BREATHE_AMP;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		set_rgb(i, b * px_falloff[i], 0.0f, 0.0f);
	}
}

/* Rotes X quer ueber das Herz, Helligkeit k (0..1).
 * Nur die per px_is_x markierten Diagonal-Pixel leuchten — alles andere hart
 * aus, sonst wird das X auf der kleinen Matrix zum roten Klecks. */
static void draw_x(float k)
{
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		set_rgb(i, px_is_x[i] ? k : 0.0f, 0.0f, 0.0f);
	}
}

/* ERROR / Verbindung verloren: rotes X, ~1 Hz Dauerblinken */
static void render_x(int64_t now)
{
	draw_x((((now / 500) % 2) == 0) ? 1.0f : 0.12f);
}

/* Scan erfolglos: rotes X blinkt genau XFAIL_BLINKS-mal, dann Default */
static void render_x_fail(int64_t elapsed)
{
	draw_x(((elapsed % XFAIL_BLINK_MS) < (XFAIL_BLINK_MS / 2)) ? 1.0f : 0.0f);
}

/* Verbinde…: gelber Spinner rotiert um die Mitte */
static void render_spinner(int64_t now)
{
	float theta = (float)now * 0.005f;
	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		float behind = fmodf(theta - px_angle[i], TWO_PI_F);
		if (behind < 0.0f) {
			behind += TWO_PI_F;
		}
		float v = expf(-behind / 0.9f);     /* hell an der Spitze, Schweif hinterher */
		set_rgb(i, v, v * 0.7f, 0.0f);      /* gelb/amber */
	}
}

/* Verbunden: animierter gruener Haken, wird ueber CHECK_DRAW_MS "gezeichnet" */
static void render_check(int64_t elapsed)
{
	/* Haken-Pixel in Zeichen-Reihenfolge: kurze Arm-Spitze -> Knick (unten)
	 * -> langer Arm hoch. Horizontal gespiegelt, weil die Spalten-Achse
	 * physisch andersrum laeuft (sonst steht der Haken falsch herum).
	 * U30,33,28,21,13,5. */
	static const uint8_t check_path[] = { 29, 32, 27, 20, 12, 4 };
	const int len = sizeof(check_path) / sizeof(check_path[0]);

	float p = (float)elapsed / (float)CHECK_DRAW_MS;
	if (p > 1.0f) {
		p = 1.0f;
	}
	int lit = (int)(p * len + 0.999f);   /* wieviele Pixel schon "gezeichnet" */

	for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
		set_rgb(i, 0.0f, 0.0f, 0.0f);
	}
	for (int k = 0; k < lit; k++) {
		set_rgb(check_path[k], 0.0f, 1.0f, 0.10f);   /* gruen, hart */
	}
}

/* ---------- Display-Task: rendert den Strang ---------- */
void display_task(void *arg)
{
	geometry_init();
	strip_init();
	self_test();

	float   period = (float)DEFAULT_PERIOD_MS;
	float   phase  = 0.0f;
	int64_t last_frame = now_ms();
	int64_t last_cycle = now_ms();
	int64_t t_boot     = now_ms();

	while (1) {
		int64_t now = now_ms();
		float dt = (float)(now - last_frame);
		last_frame = now;

#if AUTOCYCLE
		if (now - last_cycle >= AUTOCYCLE_MS) {
			last_cycle = now;
			pulse_mode = (pulse_mode + 1) % MODE_COUNT;
			ESP_LOGI(TAG, "Auto-Cycle -> %s", modes[pulse_mode].name);
		}
#endif

		bool data = have_link && ((now - last_data_ms) < DATA_TIMEOUT_MS);
		int  frame_ms = FRAME_MS;   /* wird im Tiefen-Idle hochgesetzt */

		/* Schlag-Phase laeuft mit, solange Daten kommen (Timing bleibt kohaerent) */
		bool new_beat = false;
		if (data) {
			phase += dt;
			if (phase >= period) {
				phase -= period;
				period = (float)target_period_ms;
				new_beat = true;
			}
		}

		/* ---- Status-Overlays haben Vorrang vor den Effekten ---- */
		if (have_link && t_connected_ms >= 0 && (now - t_connected_ms) < CHECK_MS) {
			render_check(now - t_connected_ms);                    /* gruener Haken */
		} else if (!have_link && t_disconnected_ms >= 0 &&
			   (now - t_disconnected_ms) < X_MS) {
			render_x(now);                                         /* rotes X */
		} else if (data) {
			render_ctx_t ctx = {                                   /* normale Effekte */
				.phase    = phase,
				.period   = period,
				.now      = now,
				.new_beat = new_beat,
			};
			modes[pulse_mode].render(&ctx);
		} else {
			/* keine Daten: Spinner -> X (3x, "erfolglos") -> Default-Atmen */
			int64_t anchor = (t_disconnected_ms >= 0) ? t_disconnected_ms : t_boot;
			int64_t since = now - anchor;
			if (since < SPINNER_MS) {
				render_spinner(now);                          /* gelb, "verbinde…" */
			} else if (since < SPINNER_MS + XFAIL_MS) {
				render_x_fail(since - SPINNER_MS);            /* rotes X, 3x blinken */
			} else {
				render_breathe(now);                          /* Default */
				frame_ms = IDLE_FRAME_MS;   /* Tiefen-Idle: Takt runter, CPU spart */
			}
		}

		led_strip_refresh(strip);
		vTaskDelay(pdMS_TO_TICKS(frame_ms));
	}
}

/* ---------- Modus-Registry (fuers Web-Portal) ---------- */
int display_mode_count(void)
{
	return MODE_COUNT;
}

const char *display_mode_name(int mode)
{
	return (mode >= 0 && mode < MODE_COUNT) ? modes[mode].name : "?";
}

void display_set_mode(int mode)
{
	if (mode >= 0 && mode < MODE_COUNT) {
		pulse_mode = (pulse_mode_t)mode;
	}
}

int display_mode_current(void)
{
	return (int)pulse_mode;
}
