/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * AYN Thor gamepad board: GD32E230 (32-pin), 12 MHz HXTAL. Pin use as found
 * in the stock firmware (thoros-review/mcu-firmware.md, section 3).
 */
#ifndef BOARD_H
#define BOARD_H

#include "gd32e23x_regs.h"

#define HXTAL_HZ		12000000UL
#define SYSCLK_HZ		72000000UL	/* AHB = APB1 = APB2 = SYSCLK */

/* Flash layout shared with the stock bootloader. */
#define FLASH_PAGE_SIZE		1024UL
#define BL_INFO_PAGE		0x08002400UL	/* erased = stay in the bootloader */
#define BL_INFO_VERSION		0x08002404UL	/* "Vnn" major number */
#define APP_BASE		0x08002800UL
#define APP_MAX_SIZE		(22UL * 1024)

/* Host link: USART1, PA2 TX / PA3 RX, AF1. */
#define LINK_TX_PIN		2
#define LINK_RX_PIN		3
#define LINK_AF			1

/* Stick sensors: two software I2C buses on port A (no I2C alternate function
 * on PA4/PA5, and I2C1 on PA0/PA1 only exists on 64 KB parts). */
#define I2C_L_SCL		0
#define I2C_L_SDA		1
#define I2C_R_SCL		4
#define I2C_R_SDA		5
#define KTH_ADDR		0x68

/* Triggers: PA6 = ADC_IN6 (left), PB0 = ADC_IN8 (right). */
#define ADC_CH_LT		6
#define ADC_CH_RT		8

/* Buttons, active low with pull-ups; index = TGP_IN_* bit. */
#define PORT_A 0
#define PORT_B 1

struct button_pin {
	uint8_t port;
	uint8_t pin;
};

static const struct button_pin button_pins[16] = {
	{ PORT_A, 9 },	/* UP */
	{ PORT_A, 10 },	/* DOWN */
	{ PORT_B, 2 },	/* LEFT */
	{ PORT_A, 8 },	/* RIGHT */
	{ PORT_A, 15 },	/* X */
	{ PORT_B, 3 },	/* Y */
	{ PORT_A, 11 },	/* A */
	{ PORT_A, 12 },	/* B */
	{ PORT_A, 7 },	/* L1 */
	{ PORT_B, 1 },	/* R1 */
	{ PORT_B, 5 },	/* SELECT */
	{ PORT_B, 8 },	/* START */
	{ PORT_A, 13 },	/* L3 (SWDIO) */
	{ PORT_A, 14 },	/* R3 (SWCLK) */
	{ PORT_B, 4 },	/* HOME */
	{ PORT_B, 7 },	/* BACK */
};

#endif /* BOARD_H */
