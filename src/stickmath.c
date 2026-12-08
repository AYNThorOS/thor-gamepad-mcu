// SPDX-License-Identifier: BSD-3-Clause
#include "stickmath.h"

/* round(32767 * sin(i * pi / 256)), i = 0..128: a quarter wave. */
static const uint16_t sin_table[129] = {
	0, 402, 804, 1206, 1608, 2009, 2410, 2811,
	3212, 3612, 4011, 4410, 4808, 5205, 5602, 5998,
	6393, 6786, 7179, 7571, 7962, 8351, 8739, 9126,
	9512, 9896, 10278, 10659, 11039, 11417, 11793, 12167,
	12539, 12910, 13279, 13645, 14010, 14372, 14732, 15090,
	15446, 15800, 16151, 16499, 16846, 17189, 17530, 17869,
	18204, 18537, 18868, 19195, 19519, 19841, 20159, 20475,
	20787, 21096, 21403, 21705, 22005, 22301, 22594, 22884,
	23170, 23452, 23731, 24007, 24279, 24547, 24811, 25072,
	25329, 25582, 25832, 26077, 26319, 26556, 26790, 27019,
	27245, 27466, 27683, 27896, 28105, 28310, 28510, 28706,
	28898, 29085, 29268, 29447, 29621, 29791, 29956, 30117,
	30273, 30424, 30571, 30714, 30852, 30985, 31113, 31237,
	31356, 31470, 31580, 31685, 31785, 31880, 31971, 32057,
	32137, 32213, 32285, 32351, 32412, 32469, 32521, 32567,
	32609, 32646, 32678, 32705, 32728, 32745, 32757, 32765,
	32767,
};

uint32_t isqrt32(uint32_t v)
{
	uint32_t res = 0;
	uint32_t bit = 1UL << 30;

	while (bit > v)
		bit >>= 2;
	while (bit) {
		if (v >= res + bit) {
			v -= res + bit;
			res = (res >> 1) + bit;
		} else {
			res >>= 1;
		}
		bit >>= 2;
	}
	return res;
}

/* Quarter-wave lookup with linear interpolation: 128 steps per quarter. */
static int32_t sin_quarter(uint32_t a)	/* a: 0..16384 */
{
	uint32_t i = a >> 7;
	uint32_t frac = a & 127;
	int32_t v0, v1;

	if (i >= 128)
		return sin_table[128];
	v0 = sin_table[i];
	v1 = sin_table[i + 1];
	return v0 + (((v1 - v0) * (int32_t)frac + 64) >> 7);
}

int32_t sin_q15(uint16_t angle)
{
	uint32_t a = angle;

	if (a < 16384)
		return sin_quarter(a);
	if (a < 32768)
		return sin_quarter(32768 - a);
	if (a < 49152)
		return -sin_quarter(a - 32768);
	return -sin_quarter(65536 - a);
}

int32_t cos_q15(uint16_t angle)
{
	return sin_q15((uint16_t)(angle + 16384));
}

static int32_t clamp32(int32_t v, int32_t lo, int32_t hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

void stick_from_sensor(uint16_t a, uint16_t m, uint16_t z, uint16_t gain_q8,
		       int16_t *x, int16_t *y)
{
	uint32_t num = ((uint32_t)m * gain_q8) >> 8;	/* m * gain, < 2^21 */
	int32_t zc = (int32_t)z - 32768;
	uint32_t den = (uint32_t)(zc < 0 ? -zc : zc);
	uint32_t s, r;

	/* Same ratio with both terms below 2^15, so the squares fit 32 bits. */
	while (num >= 32768 || den >= 32768) {
		num >>= 1;
		den >>= 1;
	}
	s = isqrt32(num * num + den * den);
	if (!s) {
		*x = 0;
		*y = 0;
		return;
	}
	r = (num << 15) / s;		/* sin(atan(num / den)) */
	if (r > Q15_ONE)
		r = Q15_ONE;

	*x = (int16_t)((sin_q15(a) * (int32_t)r) >> 15);
	*y = (int16_t)((cos_q15(a) * (int32_t)r) >> 15);
}

/* One half-axis to Q15; the result may exceed full scale (clamped to
 * +-46340 so that the sum of two squares fits 32 bits). */
static int32_t normalise(int32_t v, int32_t c, int32_t lo, int32_t hi)
{
	int32_t d = v - c;
	int32_t n;

	if (d >= 0)
		n = hi > c ? d * Q15_ONE / (hi - c) : 0;
	else
		n = c > lo ? d * Q15_ONE / (c - lo) : 0;
	return clamp32(n, -46340, 46340);
}

void stick_calibrate(const struct stick_cal *c, int32_t rx, int32_t ry,
		     int16_t *ox, int16_t *oy)
{
	int32_t nx = normalise(rx, c->cx, c->min_x, c->max_x);
	int32_t ny = normalise(ry, c->cy, c->min_y, c->max_y);
	uint32_t r = isqrt32((uint32_t)(nx * nx) + (uint32_t)(ny * ny));
	uint32_t dz = c->deadzone;
	int32_t r2;

	if (r <= dz || dz >= Q15_ONE) {
		*ox = 0;
		*oy = 0;
		return;
	}
	r2 = (int32_t)((r - dz) * Q15_ONE / (Q15_ONE - dz));
	if (r2 > Q15_ONE)
		r2 = Q15_ONE;

	*ox = (int16_t)clamp32(nx * r2 / (int32_t)r, -Q15_ONE, Q15_ONE);
	*oy = (int16_t)clamp32(ny * r2 / (int32_t)r, -Q15_ONE, Q15_ONE);
}

uint16_t trigger_calibrate(const struct trigger_cal *c, uint32_t raw)
{
	int32_t span = (int32_t)c->rest - (int32_t)c->pressed;
	int32_t v;

	if (!span)
		return 0;
	v = ((int32_t)c->rest - (int32_t)raw) * Q15_ONE / span;
	return (uint16_t)clamp32(v, 0, Q15_ONE);
}

int trigger_digital(const struct trigger_cal *c, uint16_t out, int was_on)
{
	if (was_on)
		return out > c->release_th;
	return out >= c->press_th;
}

int32_t iir_update(struct iir *f, int32_t x, unsigned int shift)
{
	if (!f->primed || !shift) {
		f->s = x * 256;
		f->primed = 1;
	} else {
		f->s += (x * 256 - f->s) >> shift;
	}
	/* Round to nearest; arithmetic shift of a negative value floors. */
	return (f->s + 128) >> 8;
}

int axis_changed(int32_t v, int32_t last, int32_t hyst)
{
	int32_t d = v - last;

	if (v == last)
		return 0;
	if (d > hyst || d < -hyst)
		return 1;
	return v == 0 || v == Q15_ONE || v == -Q15_ONE;
}

uint16_t debounce_update(struct debounce *d, uint16_t raw, uint8_t lock_ticks)
{
	uint16_t diff = raw ^ d->stable;
	uint16_t changed = 0;
	unsigned int i;

	for (i = 0; i < 16; i++) {
		if (d->lock[i]) {
			d->lock[i]--;
			continue;
		}
		if (diff & (1u << i)) {
			changed |= 1u << i;
			d->lock[i] = lock_ticks;
		}
	}
	d->stable ^= changed;
	return changed;
}

void range_reset(struct range *r)
{
	r->min = INT32_MAX;
	r->max = INT32_MIN;
}

void range_add(struct range *r, int32_t v)
{
	if (v < r->min)
		r->min = v;
	if (v > r->max)
		r->max = v;
}
