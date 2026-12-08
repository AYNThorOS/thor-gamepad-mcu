/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Minimal Cortex-M23 (ARMv8-M Baseline, no Security Extension) core access:
 * NVIC, SCB, SysTick and the few intrinsics this firmware needs. Register
 * addresses and layouts are from the ARMv8-M Architecture Reference Manual
 * (System Control Space). The names match Arm's CMSIS-Core, so the file can
 * be replaced by CMSIS core_cm23.h without touching the rest of the code.
 */
#ifndef CORTEX_M23_H
#define CORTEX_M23_H

#include <stdint.h>

#define __NVIC_PRIO_BITS 2	/* GD32E23x: 4 priority levels */

typedef struct {
	volatile uint32_t ISER[16];	/* 0xE000E100 */
	uint32_t RESERVED0[16];
	volatile uint32_t ICER[16];	/* 0xE000E180 */
	uint32_t RESERVED1[16];
	volatile uint32_t ISPR[16];	/* 0xE000E200 */
	uint32_t RESERVED2[16];
	volatile uint32_t ICPR[16];	/* 0xE000E280 */
	uint32_t RESERVED3[16];
	volatile uint32_t IABR[16];	/* 0xE000E300 */
	uint32_t RESERVED4[16];
	uint32_t RESERVED5[16];		/* 0xE000E380 (ITNS, Secure only) */
	uint32_t RESERVED6[16];
	volatile uint32_t IPR[124];	/* 0xE000E400, word access only */
} NVIC_Type;

typedef struct {
	volatile uint32_t CPUID;	/* 0xE000ED00 */
	volatile uint32_t ICSR;
	volatile uint32_t VTOR;
	volatile uint32_t AIRCR;
	volatile uint32_t SCR;
	volatile uint32_t CCR;
	uint32_t RESERVED0;
	volatile uint32_t SHPR[2];	/* SHPR2, SHPR3 */
	volatile uint32_t SHCSR;
} SCB_Type;

typedef struct {
	volatile uint32_t CTRL;		/* 0xE000E010 */
	volatile uint32_t LOAD;
	volatile uint32_t VAL;
	volatile uint32_t CALIB;
} SysTick_Type;

#define SysTick	((SysTick_Type *)0xE000E010UL)
#define NVIC	((NVIC_Type *)0xE000E100UL)
#define SCB	((SCB_Type *)0xE000ED00UL)

#define SCB_ICSR_PENDSTSET	(1UL << 26)
#define SCB_AIRCR_VECTKEY	(0x05FAUL << 16)
#define SCB_AIRCR_SYSRESETREQ	(1UL << 2)
#define SCB_SCR_SLEEPDEEP	(1UL << 2)

#define SysTick_CTRL_ENABLE	(1UL << 0)
#define SysTick_CTRL_TICKINT	(1UL << 1)
#define SysTick_CTRL_CLKSOURCE	(1UL << 2)
#define SysTick_CTRL_COUNTFLAG	(1UL << 16)

static inline void __enable_irq(void)
{
	__asm volatile("cpsie i" ::: "memory");
}

static inline void __disable_irq(void)
{
	__asm volatile("cpsid i" ::: "memory");
}

static inline uint32_t __get_PRIMASK(void)
{
	uint32_t r;

	__asm volatile("mrs %0, primask" : "=r"(r) :: "memory");
	return r;
}

static inline void __set_PRIMASK(uint32_t v)
{
	__asm volatile("msr primask, %0" :: "r"(v) : "memory");
}

static inline void __DSB(void)
{
	__asm volatile("dsb 0xF" ::: "memory");
}

static inline void __ISB(void)
{
	__asm volatile("isb 0xF" ::: "memory");
}

static inline void __WFI(void)
{
	__asm volatile("wfi");
}

static inline void NVIC_EnableIRQ(int irqn)
{
	NVIC->ISER[(uint32_t)irqn >> 5] = 1UL << ((uint32_t)irqn & 31);
}

static inline void NVIC_DisableIRQ(int irqn)
{
	NVIC->ICER[(uint32_t)irqn >> 5] = 1UL << ((uint32_t)irqn & 31);
	__DSB();
	__ISB();
}

static inline void NVIC_ClearPendingIRQ(int irqn)
{
	NVIC->ICPR[(uint32_t)irqn >> 5] = 1UL << ((uint32_t)irqn & 31);
}

/* prio: 0 (highest) .. 3 (lowest). */
static inline void NVIC_SetPriority(int irqn, uint32_t prio)
{
	uint32_t shift = 8 * ((uint32_t)irqn & 3) + (8 - __NVIC_PRIO_BITS);
	volatile uint32_t *reg;

	if (irqn < 0) {
		/* SysTick (-1) and PendSV (-2) live in SHPR3. */
		reg = &SCB->SHPR[1];
		shift = 8 * (((uint32_t)irqn + 16) & 3) + (8 - __NVIC_PRIO_BITS);
	} else {
		reg = &NVIC->IPR[(uint32_t)irqn >> 2];
	}
	*reg = (*reg & ~(0xFFUL << (shift - (8 - __NVIC_PRIO_BITS)))) |
	       ((prio & ((1UL << __NVIC_PRIO_BITS) - 1)) << shift);
}

__attribute__((noreturn)) static inline void NVIC_SystemReset(void)
{
	__DSB();
	SCB->AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
	__DSB();
	for (;;)
		;
}

#endif /* CORTEX_M23_H */
