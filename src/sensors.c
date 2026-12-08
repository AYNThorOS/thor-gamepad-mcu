// SPDX-License-Identifier: BSD-3-Clause
/*
 * KTH57xx command set (MLX90393-compatible, as used by the stock firmware;
 * the register meanings are not verified against a datasheet):
 *   0x80          exit / idle
 *   0x60 dH dL r  write register r (address byte is r << 2)
 *   0x2F          start continuous measurement, all axes + temperature
 *   0x4F          read measurement: status, then four big-endian words,
 *                 used here as T, angle, magnitude, Z
 * Every command is a write transaction followed by a separate read
 * transaction, as in the stock firmware.
 */
#include <string.h>

#include "board.h"
#include "sensors.h"
#include "system.h"

#define CMD_EXIT		0x80
#define CMD_WRITE_REG		0x60
#define CMD_START		0x2F
#define CMD_READ		0x4F

#define XFER_TIMEOUT_US		5000
#define FAIL_AFTER_ERRORS	8
#define RETRY_INIT_US		250000
#define INIT_GAP_US		2000

enum op {
	OP_NONE,
	OP_INIT,
	OP_SAMPLE,
};

struct sensor_stats sensor_stats;

static struct {
	struct swi2c_xfer x;
	uint8_t op;
	uint8_t init_mask;
	uint8_t init_step;
	uint8_t errors_in_row[2];
	uint32_t op_start;
	uint32_t next_sample;
	uint32_t interval;
	uint32_t wait_until;
	uint32_t retry_at[2];
} s;

/* Register writes of the start-up sequence; reg 0x1D differs per side. */
static const uint8_t init_regs[3][3] = {
	{ 0x1C, 0x14, 0x44 },
	{ 0x1E, 0x80, 0x00 },
	{ 0x1D, 0x00, 0x00 },	/* data high byte from reg1d_hi[] */
};
static const uint8_t reg1d_hi[2] = { 0xE0, 0x20 };

#define INIT_STEPS 5	/* exit, three register writes, start */

static void set_cmd(uint8_t len, const uint8_t *l, const uint8_t *r)
{
	s.x.wlen = len;
	memcpy(s.x.wbuf[0], l, len);
	memcpy(s.x.wbuf[1], r ? r : l, len);
}

static void start_init_step(uint32_t now)
{
	uint8_t c[4];

	memset(&s.x, 0, sizeof(s.x));
	s.x.bus_mask = s.init_mask;
	s.x.addr = KTH_ADDR;
	s.x.rlen = 1;		/* status byte */

	switch (s.init_step) {
	case 0:
		s.x.recover = 1;
		c[0] = CMD_EXIT;
		set_cmd(1, c, NULL);
		break;
	case 1:
	case 2:
	case 3: {
		const uint8_t *reg = init_regs[s.init_step - 1];
		uint8_t rc[4];

		c[0] = CMD_WRITE_REG;
		c[1] = reg[1];
		c[2] = reg[2];
		c[3] = (uint8_t)(reg[0] << 2);
		memcpy(rc, c, 4);
		if (s.init_step == 3) {
			c[1] = reg1d_hi[0];
			rc[1] = reg1d_hi[1];
		}
		set_cmd(4, c, rc);
		break;
	}
	default:
		c[0] = CMD_START;
		set_cmd(1, c, NULL);
		break;
	}
	s.op = OP_INIT;
	s.op_start = now;
	swi2c_start(&s.x);
}

static void init_done_step(uint32_t now)
{
	unsigned int b;

	if (s.init_step < INIT_STEPS - 1) {
		/* Earlier steps may legitimately not answer; only the start
		 * command's status decides. */
		s.init_step++;
		s.wait_until = now + INIT_GAP_US;
		s.op = OP_NONE;
		return;
	}

	for (b = 0; b < 2; b++) {
		if (!(s.init_mask & (1u << b)))
			continue;
		if (!s.x.nack[b] && s.x.rbuf[b][0]) {
			sensor_stats.state[b] = SENSOR_OK;
			sensor_stats.init_status[b] = s.x.rbuf[b][0];
			s.errors_in_row[b] = 0;
		} else {
			sensor_stats.state[b] = SENSOR_FAILED;
			sensor_stats.init_status[b] = 0;
			s.retry_at[b] = now + RETRY_INIT_US;
		}
	}
	s.init_mask = 0;
	s.op = OP_NONE;
	s.next_sample = now + INIT_GAP_US;
}

static void start_sample(uint32_t now, uint8_t mask)
{
	uint8_t c = CMD_READ;

	memset(&s.x, 0, sizeof(s.x));
	s.x.bus_mask = mask;
	s.x.addr = KTH_ADDR;
	s.x.rlen = 9;
	set_cmd(1, &c, NULL);
	s.op = OP_SAMPLE;
	s.op_start = now;
	swi2c_start(&s.x);
}

static void sample_done(uint32_t now)
{
	struct tgp_raw_sensor raw[2];
	unsigned int b;

	memset(raw, 0, sizeof(raw));
	for (b = 0; b < 2; b++) {
		const uint8_t *d = s.x.rbuf[b];

		if (sensor_stats.state[b] != SENSOR_OK) {
			raw[b].result = 2;
			continue;
		}
		if (!(s.x.bus_mask & (1u << b)) || s.x.nack[b]) {
			raw[b].result = 1;
			if (sensor_stats.i2c_errors[b] < UINT16_MAX)
				sensor_stats.i2c_errors[b]++;
			if (++s.errors_in_row[b] >= FAIL_AFTER_ERRORS) {
				sensor_stats.state[b] = SENSOR_FAILED;
				s.retry_at[b] = now + RETRY_INIT_US;
			}
			continue;
		}
		s.errors_in_row[b] = 0;
		raw[b].status = d[0];
		raw[b].t = (uint16_t)(d[1] << 8 | d[2]);
		raw[b].a = (uint16_t)(d[3] << 8 | d[4]);
		raw[b].m = (uint16_t)(d[5] << 8 | d[6]);
		raw[b].z = (uint16_t)(d[7] << 8 | d[8]);
	}
	sensor_stats.samples++;
	s.op = OP_NONE;
	input_sensor_sample(raw, s.op_start);
}

void sensors_set_interval(uint32_t us)
{
	s.interval = us;
}

void sensors_init(void)
{
	memset(&s, 0, sizeof(s));
	s.interval = 2000;
	sensor_stats.state[0] = SENSOR_STARTING;
	sensor_stats.state[1] = SENSOR_STARTING;
}

static int due(uint32_t now, uint32_t t)
{
	return (int32_t)(now - t) >= 0;
}

void sensors_poll(uint32_t now)
{
	unsigned int b;
	uint8_t mask;

	if (s.op != OP_NONE) {
		if (!s.x.done) {
			if ((uint32_t)(now - s.op_start) < XFER_TIMEOUT_US)
				return;
			swi2c_abort();	/* never expected: the timer stopped */
			s.x.nack[0] = s.x.nack[1] = 0xFF;
		}
		if (s.op == OP_INIT)
			init_done_step(now);
		else
			sample_done(now);
		return;
	}

	if (s.init_mask) {
		if (due(now, s.wait_until))
			start_init_step(now);
		return;
	}

	mask = 0;
	for (b = 0; b < 2; b++) {
		if (sensor_stats.state[b] == SENSOR_STARTING ||
		    (sensor_stats.state[b] == SENSOR_FAILED && due(now, s.retry_at[b])))
			mask |= 1u << b;
	}
	if (mask) {
		for (b = 0; b < 2; b++) {
			if (!(mask & (1u << b)))
				continue;
			if (sensor_stats.state[b] == SENSOR_FAILED &&
			    sensor_stats.reinits[b] < UINT16_MAX)
				sensor_stats.reinits[b]++;
			sensor_stats.state[b] = SENSOR_STARTING;
		}
		s.init_mask = mask;
		s.init_step = 0;
		start_init_step(now);
		return;
	}

	if (!due(now, s.next_sample))
		return;
	s.next_sample += s.interval;
	if (due(now, s.next_sample))
		s.next_sample = now + s.interval;	/* fell behind: no burst */

	mask = 0;
	for (b = 0; b < 2; b++)
		if (sensor_stats.state[b] == SENSOR_OK)
			mask |= 1u << b;
	if (mask) {
		start_sample(now, mask);
	} else {
		/* No sensor: still deliver a (faulted) sample so that the
		 * triggers and the report keep running. */
		memset(&s.x, 0, sizeof(s.x));
		s.op_start = now;
		sample_done(now);
	}
}
