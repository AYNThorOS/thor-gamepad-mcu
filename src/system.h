/* SPDX-License-Identifier: BSD-3-Clause */
/* Clocks, time base, watchdog, reset/fault bookkeeping, flash, image check. */
#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdint.h>

extern uint32_t sysclk_hz;
extern volatile uint32_t sys_ticks;	/* TICK_US each */

/* Boot failures before running without sensors / handing over to the
 * bootloader. */
#define SAFE_MODE_AFTER		3
#define BOOTLOADER_AFTER	6
#define HEALTHY_UPTIME_MS	10000
/* Bytes received but no valid frame this long after reset: the receive
 * path is presumed broken and the bootloader takes over (see DESIGN.md). */
#define HOST_TIMEOUT_MS		30000

struct boot_info {
	uint8_t reset_cause;	/* TGP_RST_* */
	uint8_t boot_failures;
	uint8_t hxtal_ok;
	uint8_t image_crc_ok;
	uint32_t image_crc;
	uint32_t image_crc_calc;
	uint32_t fault_pc;
	uint32_t fault_lr;
	uint16_t boot_count;
};

extern struct boot_info boot;

void boot_check(void);
/* The host was heard: a later reset is not a failed boot. */
void boot_mark_link_up(void);
void boot_mark_healthy(void);
void clock_init(void);
void timebase_init(void);
uint32_t time_us(void);
uint32_t time_ms(void);
void watchdog_start(void);
void watchdog_feed(void);
void image_check(void);

/* Erases the bootloader info page and resets: the stock bootloader then
 * stays resident and waits for an update. Never returns. */
__attribute__((noreturn)) void enter_bootloader(void);

uint8_t bootloader_major(void);

/* Hook called from SysTick at every tick, in interrupt context. */
void tick_hook(void);

/* Stack painting, for the health report. */
void stack_paint(void);
uint32_t stack_free(void);

#endif /* SYSTEM_H */
