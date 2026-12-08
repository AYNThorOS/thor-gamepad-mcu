/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Integer signal processing for the sticks and triggers. Pure C with 32-bit
 * arithmetic only (ARMv8-M Baseline has no 32x32->64 multiply instruction):
 * shared with the host unit tests.
 */
#ifndef STICKMATH_H
#define STICKMATH_H

#include <stdint.h>

#define Q15_ONE 32767

uint32_t isqrt32(uint32_t v);

/* sin/cos of a 16-bit angle (65536 = full turn), Q15. */
int32_t sin_q15(uint16_t angle);
int32_t cos_q15(uint16_t angle);

/*
 * KTH57xx angle/magnitude/axial words to a linear Cartesian stick position:
 * tilt = atan(gain * m / (z - 32768)), r = |sin(tilt)|, x = r sin(a),
 * y = r cos(a), all Q15. gain_q8 is gain * 256 (6.0 -> 1536).
 */
void stick_from_sensor(uint16_t a, uint16_t m, uint16_t z, uint16_t gain_q8,
		       int16_t *x, int16_t *y);

struct stick_cal {
	int16_t cx, cy;
	int16_t min_x, max_x, min_y, max_y;
	uint16_t deadzone;	/* Q15 of the full radius */
};

/*
 * Each half-axis is scaled so that min/max reach full scale, then a radial
 * deadzone is cut out and the rest rescaled so the output starts at 0 at the
 * deadzone edge and saturates on the unit circle.
 */
void stick_calibrate(const struct stick_cal *c, int32_t rx, int32_t ry,
		     int16_t *ox, int16_t *oy);

struct trigger_cal {
	uint16_t rest;		/* raw at rest -> 0 */
	uint16_t pressed;	/* raw fully pressed -> Q15_ONE */
	uint16_t press_th;	/* digital on at output >= press_th */
	uint16_t release_th;	/* digital off at output <= release_th */
};

uint16_t trigger_calibrate(const struct trigger_cal *c, uint32_t raw);
/* Digital state with hysteresis. */
int trigger_digital(const struct trigger_cal *c, uint16_t out, int was_on);

/* First-order IIR, state kept in Q8: y += (x - y) / 2^shift. */
struct iir {
	int32_t s;
	uint8_t primed;
};

int32_t iir_update(struct iir *f, int32_t x, unsigned int shift);

/*
 * Change detection: v moved by more than hyst from last, or reached an exact
 * rest/limit value (0 or +-full scale) it was not at. Exact zero must always
 * get through so that a released stick reads exactly centred.
 */
int axis_changed(int32_t v, int32_t last, int32_t hyst);

/* Eager debounce: an edge is taken immediately, then that input is locked
 * for lock_ticks so contact bounce cannot produce more edges. */
struct debounce {
	uint16_t stable;
	uint8_t lock[16];
};

/* Returns the set of inputs whose stable state changed. */
uint16_t debounce_update(struct debounce *d, uint16_t raw, uint8_t lock_ticks);

struct range {
	int32_t min, max;
};

void range_reset(struct range *r);
void range_add(struct range *r, int32_t v);

#endif /* STICKMATH_H */
