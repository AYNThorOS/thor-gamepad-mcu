/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Interrupt-driven software I2C master for the two stick buses (PA0/PA1 and
 * PA4/PA5). TIMER5 ticks at twice the bus clock and every tick moves the
 * bus by one half bit, so the CPU never busy-waits on the bus. Both buses
 * can run one transfer in lock-step (same address and lengths, per-bus write
 * data, per-bus read data and acknowledge results).
 *
 * A transfer is: [bus recovery], [START addr+W wbuf STOP], [START addr+R
 * rbuf STOP]. Clock stretching is not supported (SCL is push-pull), as in
 * the stock firmware.
 */
#ifndef SWI2C_H
#define SWI2C_H

#include <stdint.h>

#define SWI2C_BUS_L	(1u << 0)
#define SWI2C_BUS_R	(1u << 1)
#define SWI2C_MAX_LEN	16

/* nack[] bits */
#define SWI2C_NACK_WADDR	(1u << 0)
#define SWI2C_NACK_WDATA	(1u << 1)
#define SWI2C_NACK_RADDR	(1u << 2)

struct swi2c_xfer {
	uint8_t bus_mask;
	uint8_t addr;		/* 7-bit */
	uint8_t wlen;
	uint8_t rlen;
	uint8_t recover;	/* 9 clocks and a STOP first */
	uint8_t wbuf[2][SWI2C_MAX_LEN];
	uint8_t rbuf[2][SWI2C_MAX_LEN];
	volatile uint8_t nack[2];
	volatile uint8_t done;
};

void swi2c_init(uint32_t khz);
/* Only between transfers. */
void swi2c_set_speed(uint32_t khz);
int swi2c_busy(void);
/* The transfer must stay valid until done is set. */
void swi2c_start(struct swi2c_xfer *x);
void swi2c_abort(void);

#endif /* SWI2C_H */
