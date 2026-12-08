// SPDX-License-Identifier: BSD-3-Clause
#include "analog.h"
#include "app.h"
#include "board.h"
#include "config.h"
#include "cortex_m23.h"
#include "input.h"
#include "keys.h"
#include "link.h"
#include "sensors.h"
#include "swi2c.h"
#include "system.h"

struct config cfg;
struct app_state app;

static void nvic_cleanup(void)
{
	unsigned int i;

	/* Whatever the bootloader left enabled or pending. */
	NVIC->ICER[0] = 0xFFFFFFFFu;
	NVIC->ICER[1] = 0xFFFFFFFFu;
	NVIC->ICPR[0] = 0xFFFFFFFFu;
	NVIC->ICPR[1] = 0xFFFFFFFFu;
	RCU->AHBEN |= RCU_AHBEN_DMAEN;
	for (i = 0; i < 5; i++)
		DMA->CH[i].CTL = 0;
	DMA->INTC = 0x0FFFFFFFu;
}

static void apply_config(void)
{
	uint32_t ch;

	__disable_irq();
	ch = app.pending;
	app.pending = 0;
	__enable_irq();
	if (!ch)
		return;

	keys_set_debounce((uint32_t)cfg.key_debounce_us);
	if (!app.safe_mode) {
		sensors_set_interval((uint32_t)cfg.stick_interval_us);
		analog_set_filter((uint32_t)cfg.trigger_filter_shift);
		if (ch & CFG_CHANGED_ADC)
			analog_init(&cfg);
		if (ch & CFG_CHANGED_I2C) {
			if (swi2c_busy()) {
				/* Retry between transfers. */
				__disable_irq();
				app.pending |= CFG_CHANGED_I2C;
				__enable_irq();
			} else {
				swi2c_set_speed((uint32_t)cfg.i2c_khz);
			}
		}
	}
	input_apply_config(&cfg);
}

static void health_poll(uint32_t now_ms)
{
	static uint32_t last_health;
	struct tgp_health h;

	if (!cfg.health_interval_ms ||
	    now_ms - last_health < (uint32_t)cfg.health_interval_ms)
		return;
	health_fill(&h);
	if (event_send(TGP_EVT_HEALTH, &h, sizeof(h)))
		last_health = now_ms;
}

int main(void)
{
	static uint32_t rate_t0, rate_stick, rate_rep, rate_adc;
	uint32_t last_tick = 0;
	int healthy = 0, host_ok = 0;

	stack_paint();
	boot_check();		/* may hand over to the bootloader */
	watchdog_start();
	clock_init();
	timebase_init();
	nvic_cleanup();

	config_defaults(&cfg);
	cmd_init();
	input_init();
	link_init();
	__enable_irq();		/* legacy 0xE9 works from here on */

	image_check();
	keys_init();
	keys_set_debounce((uint32_t)cfg.key_debounce_us);

	app.safe_mode = boot.boot_failures >= SAFE_MODE_AFTER;
	if (app.safe_mode) {
		input_set_safe_mode();
	} else {
		analog_init(&cfg);
		swi2c_init((uint32_t)cfg.i2c_khz);
		sensors_init();
		sensors_set_interval((uint32_t)cfg.stick_interval_us);
	}
	input_apply_config(&cfg);

	for (;;) {
		uint32_t now = time_us();
		uint32_t ms = time_ms();

		cmd_poll();
		apply_config();
		if (!app.safe_mode)
			sensors_poll(now);
		input_poll(now);
		health_poll(ms);

		if (ms - rate_t0 >= 1000) {
			uint32_t s = sensor_stats.samples;
			uint32_t r = input_stats.reports;
			uint32_t a = adc_scans;

			app.stick_rate = (uint16_t)(s - rate_stick);
			app.report_rate = (uint16_t)(r - rate_rep);
			app.adc_rate = (uint16_t)(a - rate_adc);
			rate_stick = s;
			rate_rep = r;
			rate_adc = a;
			rate_t0 = ms;
		}

		if (!host_ok && host_seen) {
			boot_mark_link_up();
			host_ok = 1;
		}

		/*
		 * Bytes keep arriving but none of them ever made a valid
		 * frame: if our receive path is what is broken, only the
		 * bootloader can bring an update in, and the driver then
		 * reflashes. A quiet line (no host, or the level shifter
		 * off) is not a reason.
		 */
		if (!host_seen && link_rx_activity && ms >= HOST_TIMEOUT_MS)
			enter_bootloader();

		if (!healthy && ms >= HEALTHY_UPTIME_MS) {
			boot_mark_healthy();
			healthy = 1;
		}

		/* Fed only while both the main loop and SysTick run. */
		if (sys_ticks != last_tick) {
			last_tick = sys_ticks;
			watchdog_feed();
		}

		/* Until the next interrupt; SysTick wakes us at least every
		 * TICK_US. */
		__WFI();
	}
}
