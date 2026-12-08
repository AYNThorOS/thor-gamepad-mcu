/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * KTH57xx stick sensors on the software I2C buses: start-up sequence,
 * periodic sampling, fault detection and re-initialisation. Non-blocking;
 * driven by sensors_poll().
 */
#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>

#include "swi2c.h"
#include "tgp_proto.h"

enum sensor_state {
	SENSOR_OK = 0,
	SENSOR_STARTING = 1,
	SENSOR_FAILED = 2,
};

struct sensor_stats {
	uint8_t state[2];
	uint8_t init_status[2];		/* status byte after start, 0 = failed */
	uint16_t i2c_errors[2];
	uint16_t reinits[2];
	uint32_t samples;
};

extern struct sensor_stats sensor_stats;

void sensors_init(void);
void sensors_poll(uint32_t now_us);
void sensors_set_interval(uint32_t us);

/* Implemented by the input module. */
void input_sensor_sample(const struct tgp_raw_sensor raw[2], uint32_t ts_us);

#endif /* SENSORS_H */
