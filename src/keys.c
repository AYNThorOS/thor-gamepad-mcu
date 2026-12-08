// SPDX-License-Identifier: BSD-3-Clause
#include "board.h"
#include "config.h"
#include "cortex_m23.h"
#include "keys.h"
#include "stickmath.h"
#include "system.h"

volatile uint16_t keys_state;

static struct debounce db;
static volatile uint8_t lock_ticks;
static volatile uint16_t edges;
static volatile uint32_t edge_tick;
static uint32_t mask_a, mask_b;		/* button pins per port */

void keys_set_debounce(uint32_t us)
{
	uint32_t t = us / TICK_US;

	lock_ticks = (uint8_t)(t > 255 ? 255 : t);
}

void keys_init(void)
{
	unsigned int i;

	RCU->AHBEN |= RCU_AHBEN_PAEN | RCU_AHBEN_PBEN;
	mask_a = 0;
	mask_b = 0;
	for (i = 0; i < 16; i++) {
		GPIO_TypeDef *g = button_pins[i].port == PORT_A ? GPIOA : GPIOB;
		unsigned int p = button_pins[i].pin;

		/* PA13/PA14 stop being SWD here, as in the stock firmware. */
		g->PUD = (g->PUD & ~(3UL << (2 * p))) | (GPIO_PUD_PULLUP << (2 * p));
		g->CTL = (g->CTL & ~(3UL << (2 * p))) | (GPIO_MODE_INPUT << (2 * p));
		if (g == GPIOA)
			mask_a |= 1UL << p;
		else
			mask_b |= 1UL << p;
	}
	db.stable = 0;
	keys_state = 0;
	edges = 0;
}

static uint16_t read_raw(void)
{
	uint32_t a = ~GPIOA->ISTAT & mask_a;
	uint32_t b = ~GPIOB->ISTAT & mask_b;
	uint16_t raw = 0;
	unsigned int i;

	for (i = 0; i < 16; i++) {
		uint32_t m = 1UL << button_pins[i].pin;

		if ((button_pins[i].port == PORT_A ? a : b) & m)
			raw |= (uint16_t)(1u << i);
	}
	return raw;
}

/* SysTick, every TICK_US. */
void tick_hook(void)
{
	uint16_t ch = debounce_update(&db, read_raw(), lock_ticks);

	if (ch) {
		if (!edges)
			edge_tick = sys_ticks;
		edges |= ch;
		keys_state = db.stable;
	}
}

uint16_t keys_take_edges(uint32_t *first_tick)
{
	uint16_t e;

	__disable_irq();
	e = edges;
	edges = 0;
	*first_tick = edge_tick;
	__enable_irq();
	return e;
}
