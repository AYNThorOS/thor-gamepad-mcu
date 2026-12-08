/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * GD32E230 application behind the stock bootloader. The bootloader owns
 * 0x08000000-0x080023FF, its info page is 0x08002400, the application starts
 * at 0x08002800 and may use the rest of a 32 KB part. The image uses the
 * first 4 KB of SRAM, which every GD32E230 has.
 *
 * RAM layout: stack at the bottom (an overflow runs off the start of SRAM
 * and faults instead of corrupting data), then .data and .bss. The
 * reset-surviving record lives above 4 KB where the part has the SRAM
 * (system.c): the stock bootloader zero-fills the first 4 KB at every boot.
 */
MEMORY
{
	FLASH (rx)  : ORIGIN = 0x08002800, LENGTH = 22K
	RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 4K
}

STACK_SIZE = 1536;
TRAILER_SIZE = 4;	/* CRC-32 appended by tools/fwimage.py */

ENTRY(Reset_Handler)

SECTIONS
{
	.isr_vector ORIGIN(FLASH) :
	{
		__vector_table = .;
		KEEP(*(.isr_vector))
	} > FLASH

	.fw_desc ORIGIN(FLASH) + 0xD0 :
	{
		KEEP(*(.fw_desc))
	} > FLASH

	.text :
	{
		*(.text .text.*)
		*(.rodata .rodata.*)
		. = ALIGN(4);
	} > FLASH

	/DISCARD/ :
	{
		*(.ARM.exidx* .ARM.extab* .comment .note*)
	}

	.stack (NOLOAD) :
	{
		__stack_limit = .;
		. += STACK_SIZE;
		__stack_top = .;
	} > RAM

	.data :
	{
		__data_start = .;
		*(.data .data.*)
		. = ALIGN(4);
		__data_end = .;
	} > RAM AT > FLASH
	__data_load = LOADADDR(.data);

	.bss (NOLOAD) :
	{
		__bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		__bss_end = .;
	} > RAM

	__image_size = __data_load + SIZEOF(.data) - ORIGIN(FLASH);
}

ASSERT(SIZEOF(.isr_vector) <= 0xD0, "vector table overlaps the descriptor")
ASSERT(__vector_table == ORIGIN(FLASH), "vector table not at the image start")
ASSERT(__stack_limit == ORIGIN(RAM), "stack not at the bottom of SRAM")
ASSERT(__image_size % 4 == 0, "image size not word aligned")
ASSERT(__image_size + TRAILER_SIZE <= LENGTH(FLASH), "image too large")
