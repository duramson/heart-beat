/* shared_state.c -- Definition der task-uebergreifenden Brücken-Variablen. */
#include "shared_state.h"

#include "esp_timer.h"

volatile uint16_t target_period_ms  = DEFAULT_PERIOD_MS;
volatile int64_t  last_data_ms      = 0;
volatile bool     have_link         = false;
volatile int64_t  t_connected_ms    = -1;
volatile int64_t  t_disconnected_ms = -1;

int64_t now_ms(void)
{
	return esp_timer_get_time() / 1000;
}
