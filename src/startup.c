// SPDX-License-Identifier: BSD-3-Clause
/* Vector table, reset entry and the image descriptor. */
#include <stdint.h>
#include <string.h>

#include "gd32e23x_regs.h"
#include "handlers.h"
#include "tgp_proto.h"

#ifndef FW_VERSION_TEXT
#error "FW_VERSION_TEXT must be defined by the build"
#endif

extern uint32_t __stack_top[];
extern uint32_t __data_start[], __data_end[], __data_load[];
extern uint32_t __bss_start[], __bss_end[];
extern const uint8_t __image_size[];
extern const uint32_t __vector_table[];

int main(void);

/* Every other exception and interrupt is unexpected: record and reset. */
#define Default_Handler HardFault_Handler

typedef void (*vector_t)(void);

__attribute__((section(".isr_vector"), used))
const vector_t vector_table[16 + NUM_IRQS] = {
	/* Initial SP: top of SRAM, for whatever the bootloader checks; the
	 * reset handler moves the stack to the bottom of SRAM. */
	(vector_t)(SRAM_BASE + 4096),
	Reset_Handler,
	NMI_Handler,
	HardFault_Handler,
	0, 0, 0, 0, 0, 0, 0,			/* reserved on ARMv8-M Baseline */
	Default_Handler,			/* SVCall */
	0, 0,
	Default_Handler,			/* PendSV */
	SysTick_Handler,
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 0-3 */
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 4-7 */
	Default_Handler,	/* IRQ 8 */
	DMA_Channel0_IRQHandler,	/* IRQ 9 */
	Default_Handler,	/* IRQ 10 */
	DMA_Channel3_4_IRQHandler,	/* IRQ 11 */
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 12-15 */
	Default_Handler,	/* IRQ 16 */
	TIMER5_IRQHandler,	/* IRQ 17 */
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 18-21 */
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 22-25 */
	Default_Handler, Default_Handler,	/* IRQ 26-27 */
	USART1_IRQHandler,	/* IRQ 28 */
	Default_Handler, Default_Handler, Default_Handler, Default_Handler,	/* IRQ 29-32 */
	Default_Handler, Default_Handler,	/* IRQ 33-34 */
};

/* Found by the host at TGP_DESC_OFFSET in the image file. */
__attribute__((section(".fw_desc"), used))
const struct tgp_desc fw_desc = {
	.magic = TGP_DESC_MAGIC,
	.desc_version = 1,
	.proto_major = TGP_PROTO_MAJOR,
	.proto_minor = TGP_PROTO_MINOR,
	.image_size = 0,	/* filled in by tools/fwimage.py, checked against the link */
	.fw_major = FW_MAJOR,
	.fw_minor = FW_MINOR,
	.fw_patch = FW_PATCH,
	.version = FW_VERSION_TEXT,
};

__attribute__((noreturn, used)) void reset_c(void);
void reset_c(void)
{
	uint32_t *src = __data_load, *dst = __data_start;

	while (dst < __data_end)
		*dst++ = *src++;
	for (dst = __bss_start; dst < __bss_end; dst++)
		*dst = 0;
	main();
	for (;;)
		;
}

__attribute__((naked)) void Reset_Handler(void)
{
	__asm volatile(
		"cpsid i\n"
		"ldr r0, =__stack_top\n"
		"msr msp, r0\n"
		"ldr r0, =0xE000ED08\n"		/* VTOR */
		"ldr r1, =__vector_table\n"
		"str r1, [r0]\n"
		"dsb\n"
		"isb\n"
		"bl reset_c\n"
		".ltorg\n");
}
