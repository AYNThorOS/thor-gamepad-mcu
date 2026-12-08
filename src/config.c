// SPDX-License-Identifier: BSD-3-Clause
#include <stddef.h>
#include <string.h>

#include "config.h"

#define STICK_MIN_HALF_RANGE	1024	/* raw Q15 counts from centre to an end */
#define STICK_MAX_DEADZONE	16384	/* half the radius */
#define TRIGGER_MIN_SPAN	256	/* raw 12.4 counts */
#define HEALTH_MIN_INTERVAL_MS	100

struct param_desc {
	uint8_t id;
	uint8_t index;		/* int32 slot in struct config */
	uint8_t changes;	/* CFG_CHANGED_* */
	int32_t min;
	int32_t max;
};

#define SLOT(field) ((uint8_t)(offsetof(struct config, field) / sizeof(int32_t)))
#define P(_id, _field, _chg, _min, _max) \
	{ .id = (_id), .index = SLOT(_field), .changes = (_chg), .min = (_min), .max = (_max) }
#define SP(s, o, _min, _max) \
	P(TGP_P_STICK_BASE + 8 * (s) + (o), stick[s][o], CFG_CHANGED_CAL, _min, _max)
#define TP(t, o, _min, _max) \
	P(TGP_P_TRIGGER_BASE + 4 * (t) + (o), trigger[t][o], CFG_CHANGED_CAL, _min, _max)

static const struct param_desc params[] = {
	P(TGP_P_STREAM_ENABLE, stream_enable, CFG_CHANGED_STREAM, 0, 1),
	P(TGP_P_REPORT_MODE, report_mode, CFG_CHANGED_REPORT, 0, 1),
	P(TGP_P_REPORT_INTERVAL_US, report_interval_us, CFG_CHANGED_REPORT, 250, 1000000),
	P(TGP_P_HEALTH_INTERVAL_MS, health_interval_ms, CFG_CHANGED_REPORT, 0, 60000),
	P(TGP_P_INPUT_MASK, input_mask, CFG_CHANGED_REPORT, 0, (int32_t)TGP_INPUT_MASK_ALL),
	P(TGP_P_STICK_INTERVAL_US, stick_interval_us, CFG_CHANGED_SAMPLING, 500, 100000),
	/* 100 kHz keeps a sample transfer (224 half bits) well inside the
	 * sensor transfer timeout. */
	P(TGP_P_I2C_KHZ, i2c_khz, CFG_CHANGED_I2C, 100, 250),
	P(TGP_P_TILT_GAIN_Q8, tilt_gain_q8, CFG_CHANGED_SAMPLING, 64, 8192),
	P(TGP_P_STICK_FILTER_SHIFT, stick_filter_shift, CFG_CHANGED_SAMPLING, 0, 6),
	P(TGP_P_STICK_HYSTERESIS, stick_hysteresis, CFG_CHANGED_REPORT, 0, 4096),
	P(TGP_P_KEY_DEBOUNCE_US, key_debounce_us, CFG_CHANGED_SAMPLING, 0, 50000),
	P(TGP_P_ADC_OVERSAMPLE_LOG2, adc_oversample_log2, CFG_CHANGED_ADC, 4, 8),
	P(TGP_P_ADC_SAMPLE_TIME, adc_sample_time, CFG_CHANGED_ADC, 0, 7),
	P(TGP_P_TRIGGER_FILTER_SHIFT, trigger_filter_shift, CFG_CHANGED_SAMPLING, 0, 6),
	P(TGP_P_TRIGGER_HYSTERESIS, trigger_hysteresis, CFG_CHANGED_REPORT, 0, 4096),
	SP(0, TGP_SP_CENTER_X, -32767, 32767), SP(0, TGP_SP_CENTER_Y, -32767, 32767),
	SP(0, TGP_SP_MIN_X, -32767, 32767), SP(0, TGP_SP_MAX_X, -32767, 32767),
	SP(0, TGP_SP_MIN_Y, -32767, 32767), SP(0, TGP_SP_MAX_Y, -32767, 32767),
	SP(0, TGP_SP_DEADZONE, 0, STICK_MAX_DEADZONE),
	SP(1, TGP_SP_CENTER_X, -32767, 32767), SP(1, TGP_SP_CENTER_Y, -32767, 32767),
	SP(1, TGP_SP_MIN_X, -32767, 32767), SP(1, TGP_SP_MAX_X, -32767, 32767),
	SP(1, TGP_SP_MIN_Y, -32767, 32767), SP(1, TGP_SP_MAX_Y, -32767, 32767),
	SP(1, TGP_SP_DEADZONE, 0, STICK_MAX_DEADZONE),
	TP(0, TGP_TP_REST, 0, 65535), TP(0, TGP_TP_PRESSED, 0, 65535),
	TP(0, TGP_TP_PRESS_THRESHOLD, 1, 32767), TP(0, TGP_TP_RELEASE_THRESHOLD, 0, 32766),
	TP(1, TGP_TP_REST, 0, 65535), TP(1, TGP_TP_PRESSED, 0, 65535),
	TP(1, TGP_TP_PRESS_THRESHOLD, 1, 32767), TP(1, TGP_TP_RELEASE_THRESHOLD, 0, 32766),
};

void config_defaults(struct config *c)
{
	unsigned int i;

	memset(c, 0, sizeof(*c));
	c->report_interval_us = 2000;
	c->input_mask = (int32_t)TGP_INPUT_MASK_ALL;
	c->stick_interval_us = 2000;
	c->i2c_khz = 200;
	c->tilt_gain_q8 = 1536;		/* 6.0, the stock firmware's value */
	c->stick_hysteresis = 48;
	c->key_debounce_us = 5000;
	c->adc_oversample_log2 = 8;
	c->adc_sample_time = 3;		/* 28.5 ADC clocks */
	c->trigger_filter_shift = 1;
	c->trigger_hysteresis = 48;
	for (i = 0; i < 2; i++) {
		c->stick[i][TGP_SP_MIN_X] = -30000;
		c->stick[i][TGP_SP_MAX_X] = 30000;
		c->stick[i][TGP_SP_MIN_Y] = -30000;
		c->stick[i][TGP_SP_MAX_Y] = 30000;
		c->trigger[i][TGP_TP_REST] = 1480 * 16;
		c->trigger[i][TGP_TP_PRESSED] = 0;
		c->trigger[i][TGP_TP_PRESS_THRESHOLD] = 16384;
		c->trigger[i][TGP_TP_RELEASE_THRESHOLD] = 12288;
	}
}

static const struct param_desc *find_param(uint8_t id)
{
	unsigned int i;

	for (i = 0; i < sizeof(params) / sizeof(params[0]); i++)
		if (params[i].id == id)
			return &params[i];
	return NULL;
}

int config_get(const struct config *c, uint8_t id, int32_t *value)
{
	const struct param_desc *d = find_param(id);

	if (!d)
		return TGP_ERR_UNKNOWN_PARAM;
	*value = ((const int32_t *)c)[d->index];
	return TGP_OK;
}

static int half_axis_ok(int32_t lo, int32_t c, int32_t hi)
{
	return c - lo >= STICK_MIN_HALF_RANGE && hi - c >= STICK_MIN_HALF_RANGE;
}

/* Cross-field checks; returns 0 or the first param id of a bad group. */
static uint8_t config_check(const struct config *c)
{
	unsigned int i;

	for (i = 0; i < 2; i++) {
		const int32_t *s = c->stick[i];
		const int32_t *t = c->trigger[i];
		int32_t span = t[TGP_TP_REST] - t[TGP_TP_PRESSED];

		if (!half_axis_ok(s[TGP_SP_MIN_X], s[TGP_SP_CENTER_X], s[TGP_SP_MAX_X]) ||
		    !half_axis_ok(s[TGP_SP_MIN_Y], s[TGP_SP_CENTER_Y], s[TGP_SP_MAX_Y]))
			return (uint8_t)(TGP_P_STICK_BASE + 8 * i);
		if (span < TRIGGER_MIN_SPAN && span > -TRIGGER_MIN_SPAN)
			return (uint8_t)(TGP_P_TRIGGER_BASE + 4 * i);
		if (t[TGP_TP_RELEASE_THRESHOLD] >= t[TGP_TP_PRESS_THRESHOLD])
			return (uint8_t)(TGP_P_TRIGGER_BASE + 4 * i + TGP_TP_PRESS_THRESHOLD);
	}
	/* Off, or no faster than 10 per second: health must not crowd the
	 * link. */
	if (c->health_interval_ms && c->health_interval_ms < HEALTH_MIN_INTERVAL_MS)
		return TGP_P_HEALTH_INTERVAL_MS;
	return 0;
}

int config_set(struct config *c, const struct tgp_param *p, unsigned int n,
	       uint8_t *bad_id, uint32_t *changed)
{
	struct config tmp = *c;
	uint32_t chg = 0;
	unsigned int i;
	uint8_t bad;

	for (i = 0; i < n; i++) {
		const struct param_desc *d = find_param(p[i].id);
		int32_t v = p[i].value;

		*bad_id = p[i].id;
		if (!d)
			return TGP_ERR_UNKNOWN_PARAM;
		if (v < d->min || v > d->max)
			return TGP_ERR_RANGE;
		if (d->id == TGP_P_STICK_INTERVAL_US || d->id == TGP_P_REPORT_INTERVAL_US)
			v -= v % TICK_US;
		if (((int32_t *)&tmp)[d->index] != v) {
			((int32_t *)&tmp)[d->index] = v;
			chg |= d->changes;
		}
	}

	bad = config_check(&tmp);
	if (bad) {
		*bad_id = bad;
		return TGP_ERR_INCONSISTENT;
	}

	*c = tmp;
	*changed = chg;
	return TGP_OK;
}
