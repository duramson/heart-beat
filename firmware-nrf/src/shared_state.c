/* shared_state.c -- siehe Header. Startwerte: kein Link, keine Daten. */
#include <zephyr/kernel.h>

#include "shared_state.h"

volatile uint16_t target_period_ms      = DEFAULT_PERIOD_MS;
volatile int64_t  last_data_ms          = -1;
volatile bool     have_link             = false;
volatile int64_t  t_connected_ms        = -1;
volatile int64_t  t_disconnected_ms     = -1;
volatile int64_t  tap_feedback_until_ms = -1;

int64_t now_ms(void)
{
	return k_uptime_get();
}
