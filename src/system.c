// SPDX-License-Identifier: BSD-3-Clause
#include <string.h>

#include "board.h"
#include "config.h"
#include "cortex_m23.h"
#include "handlers.h"
#include "system.h"
#include "tgp_proto.h"

uint32_t sysclk_hz = 8000000;	/* IRC8M until clock_init() */
volatile uint32_t sys_ticks;
static volatile uint32_t sys_ms;
static uint32_t ms_div;
struct boot_info boot;

/*
 * The reset-surviving record (not across power-on). The stock bootloader runs
 * between our resets and zero-fills the 4 KB of SRAM it is linked for (seen on
 * the device), so the record lives above that, at NOINIT_ADDR, on parts that
 * have the SRAM there. Elsewhere it lasts one boot only. It is sealed and
 * discarded when anything else wrote to it.
 */
#define NOINIT_MAGIC 0x54474E49u
#define NOINIT_ADDR (SRAM_BASE + 4096u)
struct noinit {
	uint32_t magic;
	uint32_t boot_failures;
	uint32_t fault_pending;
	uint32_t fault_pc;
	uint32_t fault_lr;
	uint32_t boot_count;
	uint32_t link_pending;	/* this boot has not heard the host yet */
	uint32_t seal;
};
static struct noinit ni_local;
static struct noinit *ni = &ni_local;	/* until boot_check() */

static uint32_t ni_sum(void)
{
	return ~(ni->magic ^ ni->boot_failures ^ (ni->fault_pending << 8) ^
		 ni->fault_pc ^ (ni->fault_lr * 3u) ^ (ni->boot_count << 16) ^
		 (ni->link_pending << 24));
}

static void ni_seal(void)
{
	ni->seal = ni_sum();
}

extern uint32_t __stack_limit[];
extern uint32_t __stack_top[];
extern const uint8_t __image_size[];

#define STACK_PAINT 0xA5A5A5A5u

static int wait_set(volatile uint32_t *reg, uint32_t mask, uint32_t want,
		    uint32_t loops)
{
	while (loops--)
		if ((*reg & mask) == want)
			return 1;
	return 0;
}

/* Clock waits run with the watchdog started: feed it while bounded. */
static int wait_clock(volatile uint32_t *reg, uint32_t mask, uint32_t want,
		      uint32_t loops)
{
	while (loops--) {
		if ((*reg & mask) == want)
			return 1;
		watchdog_feed();
	}
	return 0;
}

/* The SRAM size in the device signature, in KB (6 on the Thor's GD32E230x6). */
static int sram_has_noinit(void)
{
	uint32_t kb = DEVSIG_DENSITY >> 16;

	return kb <= 64 && kb * 1024u >= NOINIT_ADDR - SRAM_BASE + sizeof(struct noinit);
}

void boot_check(void)
{
	uint32_t rst = RCU->RSTSCK;
	int failed = 0;

	RCU->RSTSCK = rst | RCU_RSTSCK_RSTFC;
	boot.reset_cause = (uint8_t)((rst >> 25) & 0x7F);

	if (sram_has_noinit())
		ni = (struct noinit *)NOINIT_ADDR;

	if (ni->magic != NOINIT_MAGIC || ni->seal != ni_sum() ||
	    (rst & RCU_RSTSCK_PORRSTF)) {
		memset(ni, 0, sizeof(*ni));
		ni->magic = NOINIT_MAGIC;
	}

	/*
	 * A failed boot: a watchdog reset, a recorded fault, or a reset
	 * before the previous boot heard the host. The last two do not rely
	 * on the reset flags, which the stock bootloader may clear.
	 */
	if (ni->fault_pending) {
		failed = 1;
		boot.reset_cause |= TGP_RST_FAULT;
	} else if ((rst & (RCU_RSTSCK_FWDGTRSTF | RCU_RSTSCK_WWDGTRSTF)) ||
		   ni->link_pending) {
		failed = 1;
	}
	ni->fault_pending = 0;
	ni->link_pending = 1;
	if (failed && ni->boot_failures < 255)
		ni->boot_failures++;

	if (ni->boot_count < 0xFFFF)
		ni->boot_count++;
	boot.boot_count = (uint16_t)ni->boot_count;
	boot.boot_failures = (uint8_t)ni->boot_failures;
	boot.fault_pc = ni->fault_pc;
	boot.fault_lr = ni->fault_lr;
	ni_seal();

	/* Crashing even without sensors: let the bootloader take over, the
	 * host driver then reflashes. */
	if (ni->boot_failures >= BOOTLOADER_AFTER) {
		ni->boot_failures = 0;
		ni_seal();
		enter_bootloader();
	}
}

void boot_mark_link_up(void)
{
	ni->link_pending = 0;
	ni_seal();
}

void boot_mark_healthy(void)
{
	ni->boot_failures = 0;
	ni_seal();
}

void clock_init(void)
{
	uint32_t cfg;

	/* Run from IRC8M while (re)configuring: the bootloader may have left
	 * the PLL running. */
	RCU->CTL0 |= RCU_CTL0_IRC8MEN;
	wait_clock(&RCU->CTL0, RCU_CTL0_IRC8MSTB, RCU_CTL0_IRC8MSTB, 100000);
	RCU->CFG0 = (RCU->CFG0 & ~RCU_CFG0_SCS_MASK) | RCU_CFG0_SCS_IRC8M;
	wait_clock(&RCU->CFG0, RCU_CFG0_SCSS_MASK, RCU_CFG0_SCSS_IRC8M, 100000);
	sysclk_hz = 8000000;
	RCU->CTL0 &= ~(RCU_CTL0_PLLEN | RCU_CTL0_CKMEN);
	wait_clock(&RCU->CTL0, RCU_CTL0_PLLSTB, 0, 100000);

	FMC->WS = (FMC->WS & ~FMC_WS_WSCNT_MASK) | FMC_WS_WSCNT_2 | FMC_WS_PFEN;

	cfg = RCU->CFG0 & ~(RCU_CFG0_AHBPSC_MASK | RCU_CFG0_APB1PSC_MASK |
			    RCU_CFG0_APB2PSC_MASK | RCU_CFG0_ADCPSC_MASK |
			    RCU_CFG0_PLLSEL | RCU_CFG0_PLLPREDV |
			    RCU_CFG0_PLLMF_LO_MASK | RCU_CFG0_PLLMF_HI);
	cfg |= RCU_CFG0_ADCPSC_APB2_DIV6;	/* ADC clock 12 MHz */
	RCU->CFG1 &= ~0xFUL;			/* PREDV: HXTAL / 1 */
	RCU->CFG2 = (RCU->CFG2 & ~RCU_CFG2_ADCPSC2) | RCU_CFG2_ADCSEL;

	RCU->CTL0 |= RCU_CTL0_HXTALEN;
	/* About 200 ms at 8 MHz when the crystal does not start. */
	boot.hxtal_ok = (uint8_t)wait_clock(&RCU->CTL0, RCU_CTL0_HXTALSTB,
					    RCU_CTL0_HXTALSTB, 200000);
	if (boot.hxtal_ok) {
		cfg |= RCU_CFG0_PLLSEL | RCU_CFG0_PLLMF(4);	/* 12 MHz x 6 */
	} else {
		RCU->CTL0 &= ~RCU_CTL0_HXTALEN;
		cfg |= RCU_CFG0_PLLMF(17);			/* 4 MHz x 18 */
	}
	RCU->CFG0 = cfg;

	RCU->CTL0 |= RCU_CTL0_PLLEN;
	if (!wait_clock(&RCU->CTL0, RCU_CTL0_PLLSTB, RCU_CTL0_PLLSTB, 200000))
		return;		/* stay on IRC8M; sysclk_hz says so */
	RCU->CFG0 = (RCU->CFG0 & ~RCU_CFG0_SCS_MASK) | RCU_CFG0_SCS_PLL;
	if (!wait_clock(&RCU->CFG0, RCU_CFG0_SCSS_MASK, RCU_CFG0_SCSS_PLL, 100000))
		return;
	sysclk_hz = SYSCLK_HZ;

	/* An HXTAL failure now raises NMI, which resets into the IRC8M path. */
	if (boot.hxtal_ok)
		RCU->CTL0 |= RCU_CTL0_CKMEN;
}

void timebase_init(void)
{
	SysTick->LOAD = sysclk_hz / (1000000 / TICK_US) - 1;
	SysTick->VAL = 0;
	NVIC_SetPriority(SysTick_IRQn, 2);
	SysTick->CTRL = SysTick_CTRL_CLKSOURCE | SysTick_CTRL_TICKINT |
			SysTick_CTRL_ENABLE;
}

void SysTick_Handler(void)
{
	sys_ticks++;
	if (++ms_div == 1000 / TICK_US) {
		ms_div = 0;
		sys_ms++;
	}
	tick_hook();
}

/* Thread mode only. Wraps modulo 2^32 us (about 71 minutes). */
uint32_t time_us(void)
{
	uint32_t load = SysTick->LOAD;
	uint32_t t, v, pend;

	do {
		t = sys_ticks;
		v = SysTick->VAL;
		pend = SCB->ICSR & SCB_ICSR_PENDSTSET;
	} while (t != sys_ticks);
	/* The counter reloaded but its interrupt has not run yet. */
	if (pend && v > load / 2)
		t++;
	return t * TICK_US + (load - v) / (sysclk_hz / 1000000);
}

/* Wraps modulo 2^32 ms; compare differences only. */
uint32_t time_ms(void)
{
	return sys_ms;
}

void watchdog_start(void)
{
	/* IRC40K / 8, 1250 counts: 250 ms nominal, 167..333 ms over the
	 * IRC40K tolerance (30..60 kHz). */
	FWDGT->CTL = FWDGT_KEY_ENABLE;
	FWDGT->CTL = FWDGT_KEY_UNLOCK;
	FWDGT->PSC = 1;
	FWDGT->RLD = 1250;
	wait_set(&FWDGT->STAT, FWDGT_STAT_PUD | FWDGT_STAT_RUD, 0, 1000000);
	FWDGT->CTL = FWDGT_KEY_RELOAD;
}

void watchdog_feed(void)
{
	FWDGT->CTL = FWDGT_KEY_RELOAD;
}

void image_check(void)
{
	const uint32_t *p = (const uint32_t *)APP_BASE;
	uint32_t size = (uint32_t)__image_size;
	uint32_t n;

	RCU->AHBEN |= RCU_AHBEN_CRCEN;
	CRCU->CTL = CRC_CTL_PS_32 | CRC_CTL_REV_I_WORD | CRC_CTL_REV_O;
	CRCU->POLY = 0x04C11DB7u;
	CRCU->IDATA = 0xFFFFFFFFu;
	CRCU->CTL |= CRC_CTL_RST;
	for (n = size / 4; n; n--)
		CRCU->DATA = *p++;
	boot.image_crc_calc = CRCU->DATA ^ 0xFFFFFFFFu;	/* = zlib crc32 */
	boot.image_crc = *p;
	boot.image_crc_ok = boot.image_crc == boot.image_crc_calc;
	RCU->AHBEN &= ~RCU_AHBEN_CRCEN;
}

uint8_t bootloader_major(void)
{
	uint32_t v = *(const volatile uint32_t *)BL_INFO_VERSION;

	return (uint8_t)(v > 99 ? 99 : v);
}

static int info_page_erased(void)
{
	const volatile uint32_t *p = (const volatile uint32_t *)BL_INFO_PAGE;
	unsigned int i;

	for (i = 0; i < FLASH_PAGE_SIZE / 4; i++)
		if (p[i] != 0xFFFFFFFFu)
			return 0;
	return 1;
}

void enter_bootloader(void)
{
	unsigned int tries;

	__disable_irq();
	/* A key write while unlocked would lock the controller until reset. */
	if (FMC->CTL & FMC_CTL_LK) {
		FMC->KEY = FMC_KEY1;
		FMC->KEY = FMC_KEY2;
	}
	for (tries = 0; tries < 3 && !info_page_erased(); tries++) {
		FMC->STAT = FMC_STAT_ENDF | FMC_STAT_WPERR | FMC_STAT_PGERR;
		FMC->CTL |= FMC_CTL_PER;
		FMC->ADDR = BL_INFO_PAGE;
		FMC->CTL |= FMC_CTL_START;
		while (FMC->STAT & FMC_STAT_BUSY)
			;	/* at most 4 ms; the watchdog bounds it anyway */
		FMC->CTL &= ~FMC_CTL_PER;
	}
	FMC->CTL |= FMC_CTL_LK;
	NVIC_SystemReset();
}

/* Faults: remember where, then reset. The watchdog still covers the case
 * where even this fails (e.g. a corrupt stack pointer). */
void fault_record(const uint32_t *frame);
void fault_record(const uint32_t *frame)
{
	uint32_t f = (uint32_t)frame;

	if (f >= SRAM_BASE && f + 32 <= SRAM_BASE + 4096 && !(f & 3)) {
		ni->fault_pc = frame[6];
		ni->fault_lr = frame[5];
	} else {
		ni->fault_pc = 0xFFFFFFFFu;
		ni->fault_lr = f;
	}
	ni->fault_pending = 1;
	ni_seal();
	NVIC_SystemReset();
}

__attribute__((naked)) void HardFault_Handler(void)
{
	__asm volatile(
		"mrs r0, msp\n"
		"ldr r1, =fault_record\n"
		"bx r1\n"
		".ltorg\n");
}

void NMI_Handler(void)
{
	/* HXTAL clock monitor: the clock already fell back to IRC8M. */
	RCU->INT = RCU_INT_CKMIC;
	ni->fault_pc = 0xFFFFFFFEu;
	ni->fault_lr = 0;
	ni->fault_pending = 1;
	ni_seal();
	NVIC_SystemReset();
}

void stack_paint(void)
{
	volatile uint32_t *p = __stack_limit;
	uint32_t here;

	/* Up to a little below the current frame. */
	while ((uint32_t)p < (uint32_t)&here - 64)
		*p++ = STACK_PAINT;
}

uint32_t stack_free(void)
{
	const volatile uint32_t *p = __stack_limit;

	while (p < __stack_top && *p == STACK_PAINT)
		p++;
	return (uint32_t)p - (uint32_t)__stack_limit;
}
