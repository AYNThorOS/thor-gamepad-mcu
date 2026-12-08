/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Buttons: 16 GPIO inputs with pull-ups (active low), sampled every SysTick
 * (250 us) and debounced eagerly: a press or release is reported on the
 * first sample that sees it, then that button ignores bounce for the
 * debounce time. Polling instead of EXTI: 16 inputs on two ports would need
 * all EXTI lines, and a 250 us sampling grid is well below a report period.
 */
#ifndef KEYS_H
#define KEYS_H

#include <stdint.h>

extern volatile uint16_t keys_state;	/* debounced, 1 = pressed */

void keys_init(void);
void keys_set_debounce(uint32_t us);

/*
 * Takes the buttons that changed since the last call (bit set = changed at
 * least once) and the tick of the earliest of those changes. Thread mode.
 */
uint16_t keys_take_edges(uint32_t *first_tick);

#endif /* KEYS_H */
