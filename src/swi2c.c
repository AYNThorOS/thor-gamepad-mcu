// SPDX-License-Identifier: BSD-3-Clause
#include "board.h"
#include "cortex_m23.h"
#include "handlers.h"
#include "swi2c.h"
#include "system.h"

#ifdef HOST_TEST
/* Host unit test: the bus is simulated (test/test_swi2c.c). */
void sim_bop(uint32_t v);
uint32_t sim_istat(void);
void sim_timer(int on);
#define BOP_WRITE(v)	sim_bop(v)
#define ISTAT_READ()	sim_istat()
#define TIMER_RUN()	sim_timer(1)
#define TIMER_HALT()	sim_timer(0)
#else
#define BOP_WRITE(v)	(GPIOA->BOP = (v))
#define ISTAT_READ()	(GPIOA->ISTAT)
#define TIMER_RUN()	do { TIMER5->CNT = 0; TIMER5->INTF = 0; \
			     TIMER5->CTL0 |= TIMER_CTL0_CEN; } while (0)
#define TIMER_HALT()	do { TIMER5->CTL0 &= ~TIMER_CTL0_CEN; \
			     TIMER5->INTF = 0; } while (0)
#endif

enum phase {
	PH_IDLE,
	PH_RECOVER,
	PH_RECOVER_STOP,
	PH_W_START,
	PH_W_BYTES,
	PH_W_STOP,
	PH_R_START,
	PH_R_BYTES,
	PH_R_STOP,
	PH_DONE,
};

enum sample { S_NONE, S_ACK, S_BIT };

static const uint32_t scl_pin[2] = { 1u << I2C_L_SCL, 1u << I2C_R_SCL };
static const uint32_t sda_pin[2] = { 1u << I2C_L_SDA, 1u << I2C_R_SDA };

static struct {
	struct swi2c_xfer *x;
	uint8_t phase;
	uint8_t step;		/* START/STOP sub-step, or half bit */
	uint8_t bit;		/* 0..8, 8 = acknowledge */
	uint8_t idx;		/* byte within the phase; 0 = address */
	uint8_t sample;
	uint8_t nack_flag;
	uint8_t rx[2];
	uint32_t scl;		/* pin masks of the buses in use */
	uint32_t sda;
} st;

#ifndef HOST_TEST
void swi2c_set_speed(uint32_t khz)
{
	TIMER5->CAR = sysclk_hz / (2 * khz * 1000) - 1;
	TIMER5->CNT = 0;
}

void swi2c_init(uint32_t khz)
{
	uint32_t pins = scl_pin[0] | scl_pin[1] | sda_pin[0] | sda_pin[1];
	unsigned int i;

	RCU->AHBEN |= RCU_AHBEN_PAEN;
	RCU->APB1RST |= RCU_APB1RST_TIMER5RST;
	RCU->APB1RST &= ~RCU_APB1RST_TIMER5RST;
	RCU->APB1EN |= RCU_APB1EN_TIMER5EN;

	/* Idle high before switching to outputs. SCL push-pull, SDA open
	 * drain; pull-ups on both in case the board has none. */
	BOP_WRITE(pins);
	for (i = 0; i < 2; i++) {
		uint32_t s = I2C_L_SCL, d = I2C_L_SDA;

		if (i) {
			s = I2C_R_SCL;
			d = I2C_R_SDA;
		}
		GPIOA->OMODE = (GPIOA->OMODE & ~(1UL << s)) | (1UL << d);
		GPIOA->OSPD = (GPIOA->OSPD & ~((3UL << (2 * s)) | (3UL << (2 * d)))) |
			      (GPIO_OSPD_10MHZ << (2 * s)) | (GPIO_OSPD_10MHZ << (2 * d));
		GPIOA->PUD = (GPIOA->PUD & ~((3UL << (2 * s)) | (3UL << (2 * d)))) |
			     (GPIO_PUD_PULLUP << (2 * s)) | (GPIO_PUD_PULLUP << (2 * d));
		GPIOA->CTL = (GPIOA->CTL & ~((3UL << (2 * s)) | (3UL << (2 * d)))) |
			     (GPIO_MODE_OUTPUT << (2 * s)) | (GPIO_MODE_OUTPUT << (2 * d));
	}

	TIMER5->PSC = 0;
	swi2c_set_speed(khz);
	TIMER5->CTL0 = TIMER_CTL0_ARSE;
	TIMER5->DMAINTEN = TIMER_DMAINTEN_UPIE;
	/* The ISR restarts the period, so a late tick only stretches the
	 * bus clock: this runs at the same level as the link. */
	NVIC_SetPriority(TIMER5_IRQn, 1);
	NVIC_EnableIRQ(TIMER5_IRQn);
	st.phase = PH_IDLE;
}
#endif

int swi2c_busy(void)
{
	return st.phase != PH_IDLE;
}

static void next_phase(void)
{
	struct swi2c_xfer *x = st.x;

	st.step = 0;
	st.bit = 0;
	st.idx = 0;
	for (;;) {
		st.phase++;
		switch (st.phase) {
		case PH_RECOVER:
		case PH_RECOVER_STOP:
			if (x->recover)
				return;
			break;
		case PH_W_START:
		case PH_W_BYTES:
		case PH_W_STOP:
			if (x->wlen)
				return;
			break;
		case PH_R_START:
		case PH_R_BYTES:
		case PH_R_STOP:
			if (x->rlen)
				return;
			break;
		default:
			st.phase = PH_DONE;
			return;
		}
	}
}

void swi2c_start(struct swi2c_xfer *x)
{
	if (st.phase != PH_IDLE)
		return;
	x->done = 0;
	x->nack[0] = 0;
	x->nack[1] = 0;
	st.x = x;
	st.scl = 0;
	st.sda = 0;
	if (x->bus_mask & SWI2C_BUS_L) {
		st.scl |= scl_pin[0];
		st.sda |= sda_pin[0];
	}
	if (x->bus_mask & SWI2C_BUS_R) {
		st.scl |= scl_pin[1];
		st.sda |= sda_pin[1];
	}
	st.sample = S_NONE;
	st.phase = PH_IDLE;
	next_phase();
	if (st.phase == PH_DONE) {
		st.phase = PH_IDLE;
		x->done = 1;
		return;
	}
	TIMER_RUN();
}

void swi2c_abort(void)
{
	TIMER_HALT();
	BOP_WRITE(scl_pin[0] | scl_pin[1] | sda_pin[0] | sda_pin[1]);
	if (st.x)
		st.x->done = 1;
	st.phase = PH_IDLE;
}

/* SDA levels for the bit about to be clocked, per bus: 1 = released.
 * master_tx: the master sends this byte (any address byte, or write data). */
static uint32_t bit_sda(int master_tx)
{
	struct swi2c_xfer *x = st.x;
	uint32_t set = 0;
	unsigned int b;

	if (st.bit == 8) {
		/* Acknowledge: released when the master sent the byte (the
		 * slave drives it); when reading, ACK all but the last byte. */
		if (master_tx || st.idx == x->rlen)
			return st.sda;
		return 0;
	}
	if (!master_tx)
		return st.sda;	/* the slave drives data */
	for (b = 0; b < 2; b++) {
		uint8_t byte;

		if (!(st.sda & sda_pin[b]))
			continue;
		if (st.idx == 0)
			byte = (uint8_t)((x->addr << 1) |
					 (st.phase == PH_R_BYTES ? 1 : 0));
		else
			byte = x->wbuf[b][st.idx - 1];
		if (byte & (0x80u >> st.bit))
			set |= sda_pin[b];
	}
	return set;
}

/* One half bit of an address/data byte sequence. Returns 1 at the end. */
static int byte_tick(int writing, uint8_t nbytes)
{
	struct swi2c_xfer *x = st.x;
	int master_tx = writing || st.idx == 0;
	uint32_t set;

	if (!st.step) {
		/* Clock low first, then change data while it is low. */
		BOP_WRITE(st.scl << 16);
		set = bit_sda(master_tx);
		(void)ISTAT_READ();	/* let the clock edge settle first */
		BOP_WRITE(set | ((st.sda & ~set) << 16));
		st.step = 1;
		return 0;
	}

	BOP_WRITE(st.scl);		/* clock high */
	/* Sampled at the next tick, at the end of this high phase. */
	if (st.bit == 8 && master_tx) {
		st.sample = S_ACK;
		if (st.idx)
			st.nack_flag = SWI2C_NACK_WDATA;
		else
			st.nack_flag = writing ? SWI2C_NACK_WADDR :
						 SWI2C_NACK_RADDR;
	} else if (st.bit < 8 && !master_tx) {
		st.sample = S_BIT;
	}
	st.step = 0;
	if (++st.bit < 9)
		return 0;

	st.bit = 0;
	if (!master_tx) {
		x->rbuf[0][st.idx - 1] = st.rx[0];
		x->rbuf[1][st.idx - 1] = st.rx[1];
	}
	return ++st.idx > nbytes;
}

static int stop_tick(void)
{
	switch (st.step++) {
	case 0:
		BOP_WRITE(st.scl << 16);
		(void)ISTAT_READ();
		BOP_WRITE(st.sda << 16);
		return 0;
	case 1:
		BOP_WRITE(st.scl);
		return 0;
	default:
		BOP_WRITE(st.sda);	/* SDA rises with SCL high: STOP */
		return 1;
	}
}

void TIMER5_IRQHandler(void)
{
	struct swi2c_xfer *x = st.x;
	uint32_t in = ISTAT_READ();	/* end of the previous half bit */
	unsigned int b;
	int writing;

#ifndef HOST_TEST
	/*
	 * Restart the period from here: a tick delayed by a higher or equal
	 * priority interrupt then lengthens the half bit that just ended and
	 * never shortens the next one.
	 */
	TIMER5->CNT = 0;
	TIMER5->INTF = 0;
#endif

	if (st.sample == S_ACK) {
		for (b = 0; b < 2; b++)
			if ((st.sda & sda_pin[b]) && (in & sda_pin[b]))
				x->nack[b] |= st.nack_flag;
	} else if (st.sample == S_BIT) {
		for (b = 0; b < 2; b++)
			st.rx[b] = (uint8_t)((st.rx[b] << 1) | ((in & sda_pin[b]) ? 1 : 0));
	}
	st.sample = S_NONE;

	switch (st.phase) {
	case PH_RECOVER:
		/* Nine clocks with SDA released free a slave stuck mid-byte. */
		if (!st.step) {
			BOP_WRITE((st.scl << 16) | st.sda);
			st.step = 1;
		} else {
			BOP_WRITE(st.scl);
			st.step = 0;
			if (++st.bit == 9)
				next_phase();
		}
		break;
	case PH_W_START:
	case PH_R_START:
		BOP_WRITE(st.sda << 16);	/* SDA falls with SCL high */
		next_phase();
		break;
	case PH_W_BYTES:
	case PH_R_BYTES:
		writing = st.phase == PH_W_BYTES;
		if (byte_tick(writing, writing ? x->wlen : x->rlen))
			next_phase();
		break;
	case PH_RECOVER_STOP:
	case PH_W_STOP:
	case PH_R_STOP:
		if (stop_tick())
			next_phase();
		break;
	default:
		break;
	}

	if (st.phase == PH_DONE) {
		TIMER_HALT();
		st.phase = PH_IDLE;
		x->done = 1;
	}
}
