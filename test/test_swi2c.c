// SPDX-License-Identifier: BSD-3-Clause
/*
 * swi2c against a simulated bus: the GPIO set/reset and input registers
 * are replaced (HOST_TEST hooks in swi2c.c) by a model of two open-drain
 * buses, each with an optional I2C slave that follows the protocol edge by
 * edge. TIMER5 is "running" while the test keeps calling its handler.
 */
#include <string.h>

#include "board.h"
#include "handlers.h"
#include "swi2c.h"
#include "test.h"

enum sstate { S_IDLE, S_ADDR, S_ADDR_ACK, S_WDATA, S_WDATA_ACK, S_RDATA,
	      S_RDATA_ACK, S_IGNORE };

struct slave {
	int present;
	uint8_t addr;
	int state;
	int bits;
	uint8_t shift;
	int read;
	int drive_low;		/* slave pulls SDA */
	uint8_t wlog[32];
	int wcount;
	uint8_t rdata[32];
	int rpos;
	int starts, stops;
};

static struct slave sl[2];
static uint32_t odr;		/* master output register (port A) */
static int timer_on;
static int violations;		/* SDA changed while SCL high, mid-byte */

static const unsigned int scl_bit[2] = { I2C_L_SCL, I2C_R_SCL };
static const unsigned int sda_bit[2] = { I2C_L_SDA, I2C_R_SDA };

static int line_scl(int b)
{
	return (odr >> scl_bit[b]) & 1;
}

static int line_sda(int b)
{
	return ((odr >> sda_bit[b]) & 1) && !sl[b].drive_low;
}

static void slave_drive_bit(struct slave *s)
{
	s->drive_low = !((s->shift >> 7) & 1);
}

static void slave_edge(int b, int scl0, int sda0, int scl1, int sda1)
{
	struct slave *s = &sl[b];

	if (!s->present)
		return;
	if (scl0 && scl1 && sda0 != sda1) {
		if (!sda1) {			/* START */
			s->starts++;
			s->state = S_ADDR;
			s->bits = 0;
			s->shift = 0;
			s->drive_low = 0;
		} else {			/* STOP */
			/* A STOP follows exactly one clock of a new byte;
			 * more means a byte was cut short. */
			if (s->state == S_WDATA && s->bits > 1)
				violations++;
			s->stops++;
			s->state = S_IDLE;
			s->drive_low = 0;
		}
		return;
	}
	if (!scl0 && scl1) {			/* rising: sample */
		switch (s->state) {
		case S_ADDR:
		case S_WDATA:
			s->shift = (uint8_t)(s->shift << 1 | sda1);
			s->bits++;
			break;
		case S_RDATA_ACK:
			s->read = sda1 ? 0 : 1;	/* 1: master wants more */
			break;
		default:
			break;
		}
		return;
	}
	if (scl0 && !scl1) {			/* falling: drive */
		switch (s->state) {
		case S_ADDR:
			if (s->bits < 8)
				break;
			if ((s->shift >> 1) != s->addr) {
				s->state = S_IGNORE;
				break;
			}
			s->read = s->shift & 1;
			s->drive_low = 1;	/* ACK */
			s->state = S_ADDR_ACK;
			break;
		case S_ADDR_ACK:
			s->drive_low = 0;
			s->bits = 0;
			if (s->read) {
				s->shift = s->rdata[s->rpos++];
				slave_drive_bit(s);
				s->state = S_RDATA;
			} else {
				s->state = S_WDATA;
			}
			break;
		case S_WDATA:
			if (s->bits < 8)
				break;
			s->wlog[s->wcount++] = s->shift;
			s->drive_low = 1;
			s->state = S_WDATA_ACK;
			break;
		case S_WDATA_ACK:
			s->drive_low = 0;
			s->bits = 0;
			s->state = S_WDATA;
			break;
		case S_RDATA:
			s->bits++;
			if (s->bits < 8) {
				s->shift <<= 1;
				slave_drive_bit(s);
			} else {
				s->drive_low = 0;	/* master acknowledges */
				s->state = S_RDATA_ACK;
			}
			break;
		case S_RDATA_ACK:
			if (s->read) {
				s->bits = 0;
				s->shift = s->rdata[s->rpos++];
				slave_drive_bit(s);
				s->state = S_RDATA;
			} else {
				s->state = S_IGNORE;
			}
			break;
		default:
			break;
		}
	}
}

void sim_bop(uint32_t v);
uint32_t sim_istat(void);
void sim_timer(int on);

void sim_bop(uint32_t v)
{
	int scl0[2], sda0[2], b;

	CHECK(!((v & 0xFFFF) & (v >> 16)));	/* never set and reset one pin */
	for (b = 0; b < 2; b++) {
		scl0[b] = line_scl(b);
		sda0[b] = line_sda(b);
	}
	odr = (odr | (v & 0xFFFF)) & ~(v >> 16);
	for (b = 0; b < 2; b++) {
		/* Both lines changing in one write would be ambiguous. */
		if (scl0[b] != line_scl(b) && sda0[b] != line_sda(b))
			violations++;
		slave_edge(b, scl0[b], sda0[b], line_scl(b), line_sda(b));
	}
}

uint32_t sim_istat(void)
{
	uint32_t v = odr;
	int b;

	for (b = 0; b < 2; b++)
		if (sl[b].drive_low)
			v &= ~(1u << sda_bit[b]);
	return v;
}

void sim_timer(int on)
{
	timer_on = on;
}

static int run(struct swi2c_xfer *x)
{
	int ticks = 0;

	swi2c_start(x);
	while (timer_on && ticks < 100000) {
		TIMER5_IRQHandler();
		ticks++;
	}
	return ticks;
}

static void reset_bus(void)
{
	int b;

	memset(sl, 0, sizeof(sl));
	for (b = 0; b < 2; b++) {
		sl[b].addr = KTH_ADDR;
		sl[b].state = S_IDLE;
	}
	odr = (1u << I2C_L_SCL) | (1u << I2C_L_SDA) | (1u << I2C_R_SCL) |
	      (1u << I2C_R_SDA);
	violations = 0;
}

void test_swi2c(void)
{
	static struct swi2c_xfer x;
	int i, ticks;

	/* Sensor read on both buses; only the left sensor is present. */
	reset_bus();
	sl[0].present = 1;
	for (i = 0; i < 9; i++)
		sl[0].rdata[i] = (uint8_t)(0xA0 + i * 0x11);
	memset(&x, 0, sizeof(x));
	x.bus_mask = SWI2C_BUS_L | SWI2C_BUS_R;
	x.addr = KTH_ADDR;
	x.wlen = 1;
	x.wbuf[0][0] = 0x4F;
	x.wbuf[1][0] = 0x4F;
	x.rlen = 9;
	ticks = run(&x);
	CHECK(x.done);
	CHECK(!swi2c_busy());
	CHECK_EQ(x.nack[0], 0);
	/* The write phase runs to the end on a NACKed bus (both buses move
	 * in lock-step), so its data byte is NACKed too. */
	CHECK_EQ(x.nack[1], SWI2C_NACK_WADDR | SWI2C_NACK_WDATA | SWI2C_NACK_RADDR);
	CHECK_EQ(sl[0].wcount, 1);
	CHECK_EQ(sl[0].wlog[0], 0x4F);
	CHECK(!memcmp(x.rbuf[0], sl[0].rdata, 9));
	CHECK_EQ(sl[0].starts, 2);
	CHECK_EQ(sl[0].stops, 2);
	CHECK_EQ(sl[0].rpos, 9);		/* NACK after the last byte */
	CHECK_EQ(violations, 0);
	/* 2 x (start + 9 bits per byte x 2 + stop): (1 + 18 + 18 + 3) +
	 * (1 + 18 * 10 + 3) half bits. */
	CHECK_EQ(ticks, (1 + 2 * 9 * 2 + 3) + (1 + 2 * 9 * 10 + 3));
	/* Bus released at the end. */
	CHECK_EQ(sim_istat() & 0x33, 0x33);

	/* Per-bus write data with recovery first; both sensors present. */
	reset_bus();
	sl[0].present = 1;
	sl[1].present = 1;
	memset(&x, 0, sizeof(x));
	x.bus_mask = SWI2C_BUS_L | SWI2C_BUS_R;
	x.addr = KTH_ADDR;
	x.recover = 1;
	x.wlen = 4;
	memcpy(x.wbuf[0], "\x60\xE0\x00\x74", 4);
	memcpy(x.wbuf[1], "\x60\x20\x00\x74", 4);
	x.rlen = 1;
	sl[0].rdata[0] = 0x11;
	sl[1].rdata[0] = 0x22;
	run(&x);
	CHECK(x.done);
	CHECK_EQ(x.nack[0], 0);
	CHECK_EQ(x.nack[1], 0);
	CHECK_EQ(sl[0].wcount, 4);
	CHECK_EQ(sl[1].wcount, 4);
	CHECK(!memcmp(sl[0].wlog, x.wbuf[0], 4));
	CHECK(!memcmp(sl[1].wlog, x.wbuf[1], 4));
	CHECK_EQ(x.rbuf[0][0], 0x11);
	CHECK_EQ(x.rbuf[1][0], 0x22);
	CHECK_EQ(sl[0].stops, 3);		/* recovery STOP + 2 */
	CHECK_EQ(violations, 0);

	/* Wrong address: NACKed on every phase, still completes. */
	reset_bus();
	sl[0].present = 1;
	sl[0].addr = 0x0C;
	memset(&x, 0, sizeof(x));
	x.bus_mask = SWI2C_BUS_L;
	x.addr = KTH_ADDR;
	x.wlen = 1;
	x.rlen = 1;
	run(&x);
	CHECK(x.done);
	CHECK_EQ(x.nack[0], SWI2C_NACK_WADDR | SWI2C_NACK_WDATA | SWI2C_NACK_RADDR);
	CHECK_EQ(x.rbuf[0][0], 0xFF);		/* released line reads ones */

	/* Single bus: the other bus's pins are never touched. */
	reset_bus();
	sl[1].present = 1;
	odr &= ~(1u << I2C_L_SDA);		/* marker on the unused bus */
	memset(&x, 0, sizeof(x));
	x.bus_mask = SWI2C_BUS_R;
	x.addr = KTH_ADDR;
	x.rlen = 2;
	run(&x);
	CHECK_EQ(x.nack[1], 0);
	CHECK_EQ(odr & (1u << I2C_L_SDA), 0);
	CHECK(odr & (1u << I2C_L_SCL));

	/* Nothing to do: completes at once without starting the timer. */
	memset(&x, 0, sizeof(x));
	x.bus_mask = SWI2C_BUS_L;
	swi2c_start(&x);
	CHECK(x.done);
	CHECK(!timer_on);
}
