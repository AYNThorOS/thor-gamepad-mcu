// SPDX-License-Identifier: BSD-3-Clause
#include <string.h>

#include "analog.h"
#include "app.h"
#include "input.h"
#include "keys.h"
#include "link.h"
#include "sensors.h"
#include "stickmath.h"
#include "system.h"

#define STICK_BIT(s)	(1u << (TGP_IN_LEFT_STICK + (s)))
#define TRIGGER_BIT(t)	(1u << (TGP_IN_L2 + (t)))

struct input_stats input_stats;

static struct {
	/* configuration */
	struct stick_cal scal[2];
	struct trigger_cal tcal[2];
	uint32_t mask;
	int32_t stick_hyst;
	int32_t trig_hyst;
	uint32_t interval_us;
	uint16_t tilt_gain;
	uint8_t stick_shift;
	uint8_t mode;
	uint8_t streaming;
	uint8_t safe;

	/* processing state */
	struct iir sf[2][2];
	struct tgp_raw_sensor raw[2];
	uint32_t raw_ts;
	int16_t pre[4];			/* uncalibrated stick, Q15 */
	struct range range[6];		/* 4 stick axes, 2 triggers */
	uint32_t last_adc_scans;
	uint8_t trig_on[2];

	/* report state */
	struct tgp_input cur;		/* current values, not yet masked */
	struct tgp_input sent;		/* last frame sent */
	uint8_t pending;		/* analog change waiting for the interval */
	uint8_t urgent;			/* edge: send at once */
	uint8_t first;
	uint32_t pending_ts;		/* oldest unreported change */
	uint32_t last_report;
} in;

static void range_reset_all(void)
{
	unsigned int i;

	for (i = 0; i < 6; i++)
		range_reset(&in.range[i]);
}

void input_init(void)
{
	memset(&in, 0, sizeof(in));
	range_reset_all();
}

void input_set_safe_mode(void)
{
	in.safe = 1;
	in.cur.flags |= TGP_INF_LEFT_SENSOR_FAULT | TGP_INF_RIGHT_SENSOR_FAULT;
}

void input_apply_config(const struct config *c)
{
	unsigned int i;

	for (i = 0; i < 2; i++) {
		const int32_t *s = c->stick[i];
		const int32_t *t = c->trigger[i];

		in.scal[i].cx = (int16_t)s[TGP_SP_CENTER_X];
		in.scal[i].cy = (int16_t)s[TGP_SP_CENTER_Y];
		in.scal[i].min_x = (int16_t)s[TGP_SP_MIN_X];
		in.scal[i].max_x = (int16_t)s[TGP_SP_MAX_X];
		in.scal[i].min_y = (int16_t)s[TGP_SP_MIN_Y];
		in.scal[i].max_y = (int16_t)s[TGP_SP_MAX_Y];
		in.scal[i].deadzone = (uint16_t)s[TGP_SP_DEADZONE];
		in.tcal[i].rest = (uint16_t)t[TGP_TP_REST];
		in.tcal[i].pressed = (uint16_t)t[TGP_TP_PRESSED];
		in.tcal[i].press_th = (uint16_t)t[TGP_TP_PRESS_THRESHOLD];
		in.tcal[i].release_th = (uint16_t)t[TGP_TP_RELEASE_THRESHOLD];
	}
	/* Newly masked inputs are released on the host at once. */
	if (in.streaming && (uint32_t)c->input_mask != in.mask) {
		if (!in.pending && !in.urgent)
			in.pending_ts = time_us();
		in.urgent = 1;
	}
	in.mask = (uint32_t)c->input_mask;
	in.stick_hyst = c->stick_hysteresis;
	in.trig_hyst = c->trigger_hysteresis;
	in.interval_us = (uint32_t)c->report_interval_us;
	in.tilt_gain = (uint16_t)c->tilt_gain_q8;
	in.stick_shift = (uint8_t)c->stick_filter_shift;
	in.mode = (uint8_t)c->report_mode;

	if (c->stream_enable && !in.streaming) {
		in.first = 1;
		in.urgent = 1;
		in.pending_ts = time_us();
	}
	in.streaming = (uint8_t)c->stream_enable;
	/* A mask or calibration change is reported without waiting. */
	if (in.streaming && !in.pending) {
		in.pending = 1;
		in.pending_ts = time_us();
	}
}

static void mark_change(uint32_t ts)
{
	if (!in.pending && !in.urgent)
		in.pending_ts = ts;
	in.pending = 1;
}

static void check_analog(uint32_t ts);

static int changed_vs_sent(int32_t v, int32_t sent, int32_t hyst)
{
	return axis_changed(v, sent, hyst);
}

/* Called by sensors_poll() with each completed sample of both sticks. */
void input_sensor_sample(const struct tgp_raw_sensor raw[2], uint32_t ts)
{
	unsigned int b;
	int16_t out[4];
	uint8_t flags = in.cur.flags;

	in.raw[0] = raw[0];
	in.raw[1] = raw[1];
	in.raw_ts = ts;
	input_stats.stick_samples++;

	for (b = 0; b < 2; b++) {
		uint8_t fault = b ? TGP_INF_RIGHT_SENSOR_FAULT : TGP_INF_LEFT_SENSOR_FAULT;
		int16_t x, y;

		if (raw[b].result) {
			flags |= fault;
			in.sf[b][0].primed = 0;
			in.sf[b][1].primed = 0;
			out[2 * b] = 0;
			out[2 * b + 1] = 0;
			continue;
		}
		flags &= (uint8_t)~fault;
		stick_from_sensor(raw[b].a, raw[b].m, raw[b].z, in.tilt_gain, &x, &y);
		x = (int16_t)iir_update(&in.sf[b][0], x, in.stick_shift);
		y = (int16_t)iir_update(&in.sf[b][1], y, in.stick_shift);
		in.pre[2 * b] = x;
		in.pre[2 * b + 1] = y;
		range_add(&in.range[2 * b], x);
		range_add(&in.range[2 * b + 1], y);
		stick_calibrate(&in.scal[b], x, y, &out[2 * b], &out[2 * b + 1]);
	}

	in.cur.lx = out[0];
	in.cur.ly = out[1];
	in.cur.rx = out[2];
	in.cur.ry = out[3];
	if (flags != in.cur.flags) {
		in.cur.flags = flags;
		mark_change(ts);
	}
	check_analog(ts);
}

static void update_triggers(uint32_t now)
{
	uint32_t scans = adc_scans;
	unsigned int t;
	uint16_t v[2];

	if (in.safe || scans == in.last_adc_scans)
		return;
	in.last_adc_scans = scans;
	for (t = 0; t < 2; t++) {
		uint16_t r = trigger_raw[t];
		int on;

		range_add(&in.range[4 + t], r);
		v[t] = trigger_calibrate(&in.tcal[t], r);
		on = trigger_digital(&in.tcal[t], v[t], in.trig_on[t]);
		if (on != in.trig_on[t]) {
			in.trig_on[t] = (uint8_t)on;
			if (in.mask & TRIGGER_BIT(t)) {
				if (!in.pending && !in.urgent)
					in.pending_ts = now;
				in.urgent = 1;
			}
		}
	}
	in.cur.lt = v[0];
	in.cur.rt = v[1];
	check_analog(now);
}

/* The frame as sent: masked inputs read as released / centred. */
static void build(struct tgp_input *f, uint16_t buttons, uint32_t ts)
{
	*f = in.cur;
	f->timestamp_us = ts;
	f->buttons = buttons & in.mask & TGP_BUTTONS_MASK;
	if (in.mask & TRIGGER_BIT(0)) {
		if (in.trig_on[0])
			f->buttons |= TRIGGER_BIT(0);
	} else {
		f->lt = 0;
	}
	if (in.mask & TRIGGER_BIT(1)) {
		if (in.trig_on[1])
			f->buttons |= TRIGGER_BIT(1);
	} else {
		f->rt = 0;
	}
	if (!(in.mask & STICK_BIT(0))) {
		f->lx = 0;
		f->ly = 0;
	}
	if (!(in.mask & STICK_BIT(1))) {
		f->rx = 0;
		f->ry = 0;
	}
	if (in.first)
		f->flags |= TGP_INF_FIRST;
}

/* At most this many input frames waiting in the TX ring: when the link is
 * slower than the reports (115200 fallback), send the newest values later
 * rather than queue stale ones. */
#define INPUT_TX_BACKLOG	(2 * (TGP_OVERHEAD + sizeof(struct tgp_input)))

static int send(const struct tgp_input *f)
{
	if (link_tx_backlog() > INPUT_TX_BACKLOG ||
	    !event_send(TGP_EVT_INPUT, f, sizeof(*f))) {
		if (input_stats.tx_dropped < UINT16_MAX)
			input_stats.tx_dropped++;
		return 0;
	}
	in.sent = *f;
	in.first = 0;
	input_stats.reports++;
	return 1;
}

static int analog_changed(const struct tgp_input *f)
{
	const struct tgp_input *s = &in.sent;

	return changed_vs_sent(f->lx, s->lx, in.stick_hyst) ||
	       changed_vs_sent(f->ly, s->ly, in.stick_hyst) ||
	       changed_vs_sent(f->rx, s->rx, in.stick_hyst) ||
	       changed_vs_sent(f->ry, s->ry, in.stick_hyst) ||
	       changed_vs_sent(f->lt, s->lt, in.trig_hyst) ||
	       changed_vs_sent(f->rt, s->rt, in.trig_hyst) ||
	       ((f->flags ^ s->flags) & (uint8_t)~TGP_INF_FIRST);
}

/*
 * A stick or analog trigger that moved past its hysteresis since the last
 * frame makes a report pending; input_poll() sends it at the report interval.
 * Masked inputs read as centred in the frame, so they never count.
 */
static void check_analog(uint32_t ts)
{
	struct tgp_input f;

	if (!in.streaming || in.pending || in.urgent)
		return;
	build(&f, 0, ts);
	if (analog_changed(&f))
		mark_change(ts);
}

void input_poll(uint32_t now)
{
	uint32_t edge_tick;
	uint16_t edges = keys_take_edges(&edge_tick);
	uint16_t buttons = keys_state;
	struct tgp_input f;

	update_triggers(now);

	if (!in.streaming) {
		in.pending = 0;
		in.urgent = 0;
		return;
	}

	edges &= (uint16_t)in.mask;
	if (edges) {
		uint32_t ets = edge_tick * TICK_US;
		/* A press and release both inside one poll: send the
		 * intermediate state too, so that the tap is not lost. */
		uint16_t lost = edges & (uint16_t)~(buttons ^ in.sent.buttons);

		if (!in.pending && !in.urgent)
			in.pending_ts = ets;
		in.urgent = 1;
		if (lost) {
			build(&f, (uint16_t)(in.sent.buttons ^ lost), ets);
			if (!send(&f))
				return;		/* TX full: retry next poll */
		}
	}

	if (in.mode == REPORT_MODE_FIXED) {
		if ((uint32_t)(now - in.last_report) < in.interval_us && !in.first)
			return;
		build(&f, buttons, now);
	} else {
		if (!in.urgent) {
			if (!in.pending ||
			    (uint32_t)(now - in.last_report) < in.interval_us)
				return;
			build(&f, buttons, in.pending_ts);
			if (!analog_changed(&f)) {
				in.pending = 0;	/* moved back within hysteresis */
				return;
			}
		} else {
			build(&f, buttons, in.pending_ts);
		}
	}

	if (!send(&f))
		return;
	in.last_report = now;
	in.pending = 0;
	in.urgent = 0;
}

void input_fill_raw(struct tgp_raw_rsp *r, int reset_range)
{
	unsigned int i;

	r->timestamp_us = in.raw_ts;
	r->sensor[0] = in.raw[0];
	r->sensor[1] = in.raw[1];
	for (i = 0; i < 4; i++) {
		const struct range *g = &in.range[i];
		int empty = g->min > g->max;

		r->stick[i] = in.pre[i];
		r->stick_min[i] = (int16_t)(empty ? 0 : g->min);
		r->stick_max[i] = (int16_t)(empty ? 0 : g->max);
	}
	for (i = 0; i < 2; i++) {
		const struct range *g = &in.range[4 + i];
		int empty = g->min > g->max;

		r->trigger[i] = trigger_raw[i];
		r->trigger_min[i] = (uint16_t)(empty ? 0 : g->min);
		r->trigger_max[i] = (uint16_t)(empty ? 0 : g->max);
	}
	r->buttons = keys_state;
	if (reset_range)
		range_reset_all();
}
