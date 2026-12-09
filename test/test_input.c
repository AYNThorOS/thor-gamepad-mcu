// SPDX-License-Identifier: BSD-3-Clause
/* Report scheduling of input.c, with the hardware it reads stubbed out. */
#include <string.h>

#include "analog.h"
#include "app.h"
#include "config.h"
#include "input.h"
#include "keys.h"
#include "link.h"
#include "sensors.h"
#include "system.h"
#include "test.h"

volatile uint16_t trigger_raw[2];
volatile uint32_t adc_scans;
volatile uint16_t keys_state;

static uint32_t now_us;
static uint16_t edges;
static struct tgp_input last;
static unsigned int frames;

uint16_t keys_take_edges(uint32_t *first_tick)
{
	uint16_t e = edges;

	*first_tick = 0;
	edges = 0;
	return e;
}

uint32_t time_us(void)
{
	return now_us;
}

size_t link_tx_backlog(void)
{
	return 0;
}

int event_send(uint8_t type, const void *payload, size_t len)
{
	if (type == TGP_EVT_INPUT && len == sizeof(last)) {
		memcpy(&last, payload, len);
		frames++;
	}
	return 1;
}

/* One sample of both sticks: the left one deflected by m (0 = centred). */
static void sample(uint16_t m, uint32_t ts)
{
	struct tgp_raw_sensor raw[2];

	memset(raw, 0, sizeof(raw));
	raw[0].m = m;
	raw[0].z = 32768 + 10000;
	raw[1].z = 32768 + 10000;
	input_sensor_sample(raw, ts);
}

static void triggers(uint16_t left, uint16_t right)
{
	trigger_raw[0] = left;
	trigger_raw[1] = right;
	adc_scans++;
}

void test_input(void)
{
	struct config c;
	uint32_t t = 1000000;
	unsigned int n;
	int16_t ly;

	config_defaults(&c);
	c.stream_enable = 1;
	now_us = t;
	input_init();
	triggers(1480 * 16, 1480 * 16);		/* at rest */
	input_apply_config(&c);

	/* The first frame after stream enable goes out at once. */
	sample(0, t);
	input_poll(t);
	CHECK_EQ(frames, 1);
	CHECK(last.flags & TGP_INF_FIRST);

	/* Nothing moves: nothing is sent. */
	for (n = 0; n < 10; n++) {
		t += 2000;
		sample(0, t);
		input_poll(t);
	}
	CHECK_EQ(frames, 1);

	/* A stick moves, with no button or trigger edge: it is reported within
	 * one report interval. */
	t += 2000;
	sample(2000, t);
	input_poll(t);
	t += c.report_interval_us;
	input_poll(t);
	CHECK_EQ(frames, 2);
	CHECK(last.ly > 16384);
	ly = last.ly;

	/* Held still: no more frames. */
	for (n = 0; n < 10; n++) {
		t += 2000;
		sample(2000, t);
		input_poll(t);
	}
	CHECK_EQ(frames, 2);

	/* Back to the centre: reported too. */
	t += 2000;
	sample(0, t);
	t += c.report_interval_us;
	input_poll(t);
	CHECK_EQ(frames, 3);
	CHECK_EQ(last.ly, 0);
	CHECK(ly != last.ly);

	/* A trigger pressed a quarter of the way (no digital edge) is reported. */
	t += 2000;
	triggers(1480 * 12, 1480 * 16);
	input_poll(t);
	t += c.report_interval_us;
	input_poll(t);
	CHECK_EQ(frames, 4);
	CHECK(last.lt > 4096 && last.lt < 16384);
	CHECK_EQ(last.buttons & (1u << TGP_IN_L2), 0);

	/* A masked stick moving sends nothing. */
	c.input_mask = (int32_t)(TGP_INPUT_MASK_ALL & ~(1u << TGP_IN_LEFT_STICK));
	now_us = t;
	input_apply_config(&c);
	t += c.report_interval_us;
	input_poll(t);
	n = frames;
	for (t += 2000; t < 1200000; t += 2000) {
		sample((t / 2000) % 2 ? 2000 : 4000, t);
		input_poll(t);
	}
	CHECK_EQ(frames, n);

	/* Not streaming: nothing at all. */
	c.stream_enable = 0;
	c.input_mask = (int32_t)TGP_INPUT_MASK_ALL;
	now_us = t;
	input_apply_config(&c);
	n = frames;
	sample(4000, t);
	t += c.report_interval_us;
	input_poll(t);
	CHECK_EQ(frames, n);
}
