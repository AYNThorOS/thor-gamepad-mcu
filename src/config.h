/* SPDX-License-Identifier: BSD-3-Clause */
/* Runtime parameters (TGP_CMD_SET_PARAM). Pure C. */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

#include "tgp_proto.h"

struct config {
	int32_t stream_enable;
	int32_t report_mode;
	int32_t report_interval_us;
	int32_t health_interval_ms;
	int32_t input_mask;
	int32_t stick_interval_us;
	int32_t i2c_khz;
	int32_t tilt_gain_q8;
	int32_t stick_filter_shift;
	int32_t stick_hysteresis;
	int32_t key_debounce_us;
	int32_t adc_oversample_log2;
	int32_t adc_sample_time;
	int32_t trigger_filter_shift;
	int32_t trigger_hysteresis;
	int32_t stick[2][TGP_SP_COUNT];
	int32_t trigger[2][TGP_TP_COUNT];
};

/* What a committed change needs to reconfigure. */
#define CFG_CHANGED_STREAM	(1u << 0)
#define CFG_CHANGED_ADC		(1u << 1)
#define CFG_CHANGED_I2C		(1u << 2)
#define CFG_CHANGED_SAMPLING	(1u << 3)
#define CFG_CHANGED_CAL		(1u << 4)
#define CFG_CHANGED_REPORT	(1u << 5)

#define REPORT_MODE_ON_CHANGE	0
#define REPORT_MODE_FIXED	1

/* Scheduler tick; intervals are rounded down to multiples of it. */
#define TICK_US			250

void config_defaults(struct config *c);

/* Returns 0 and sets *value, or TGP_ERR_UNKNOWN_PARAM. */
int config_get(const struct config *c, uint8_t id, int32_t *value);

/*
 * Applies n parameters atomically. Returns TGP_OK and the CFG_CHANGED_* set
 * in *changed, or an error status with the offending id in *bad_id; c is
 * then unchanged.
 */
int config_set(struct config *c, const struct tgp_param *p, unsigned int n,
	       uint8_t *bad_id, uint32_t *changed);

#endif /* CONFIG_H */
