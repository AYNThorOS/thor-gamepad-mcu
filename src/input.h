/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Input pipeline: sensor samples and trigger conversions are converted,
 * filtered and calibrated here, and INPUT frames are scheduled.
 *
 * On-change mode: a button or digital trigger edge is sent at once; analog
 * changes beyond the hysteresis are sent at most once per report interval.
 * Fixed mode: one frame per report interval whatever changed.
 */
#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

#include "config.h"
#include "tgp_proto.h"

struct input_stats {
	uint32_t reports;
	uint32_t stick_samples;
	uint16_t tx_dropped;
};

extern struct input_stats input_stats;

void input_init(void);
void input_apply_config(const struct config *c);
/* No sensors and no ADC: sticks and triggers read as faulted / released. */
void input_set_safe_mode(void);
void input_poll(uint32_t now_us);
void input_fill_raw(struct tgp_raw_rsp *r, int reset_range);

#endif /* INPUT_H */
