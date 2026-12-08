// SPDX-License-Identifier: BSD-3-Clause
#include <math.h>
#include <stdlib.h>

#include "stickmath.h"
#include "test.h"

#define PI 3.14159265358979323846

static void test_isqrt(void)
{
	static const uint32_t v[] = { 0, 1, 2, 3, 4, 15, 16, 17, 65535, 65536,
				      0x3FFFFFFF, 0x40000000, 0xFFFFFFFE, 0xFFFFFFFF };
	unsigned int i;
	uint32_t x = 12345;

	for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		uint64_t r = isqrt32(v[i]);

		CHECK(r * r <= v[i] && (r + 1) * (r + 1) > v[i]);
	}
	for (i = 0; i < 100000; i++) {
		uint64_t r;

		x = x * 1664525u + 1013904223u;
		r = isqrt32(x);
		CHECK(r * r <= x && (r + 1) * (r + 1) > x);
	}
}

static void test_sin(void)
{
	int max_err = 0;
	unsigned int a;

	for (a = 0; a < 65536; a++) {
		double ref = 32767.0 * sin(a * 2 * PI / 65536);
		int e = abs(sin_q15((uint16_t)a) - (int)lround(ref));
		int ec = abs(cos_q15((uint16_t)a) -
			     (int)lround(32767.0 * cos(a * 2 * PI / 65536)));

		if (e > max_err)
			max_err = e;
		if (ec > max_err)
			max_err = ec;
	}
	CHECK(max_err <= 2);
}

static void test_from_sensor(void)
{
	int16_t x, y, lx = 0;
	unsigned int m;
	double worst = 0;

	stick_from_sensor(12345, 0, 40000, 1536, &x, &y);
	CHECK_EQ(x, 0);
	CHECK_EQ(y, 0);
	stick_from_sensor(0, 0, 32768, 1536, &x, &y);	/* degenerate */
	CHECK_EQ(x, 0);
	CHECK_EQ(y, 0);

	/* Full tilt (axial field 0): unit radius in the given direction. */
	stick_from_sensor(0, 1000, 32768, 1536, &x, &y);
	CHECK(abs(x) <= 1 && y >= 32765);
	stick_from_sensor(16384, 1000, 32768, 1536, &x, &y);
	CHECK(x >= 32765 && abs(y) <= 1);
	stick_from_sensor(32768, 1000, 32768, 1536, &x, &y);
	CHECK(abs(x) <= 1 && y <= -32765);

	/* Radius = sin(atan(gain m / |z|)), monotonic in m. */
	for (m = 0; m < 65536; m += 97) {
		uint16_t z = 32768 + 9000;
		double t = 6.0 * m / 9000.0;
		double ref = 32767.0 * t / sqrt(1 + t * t);
		double r;

		stick_from_sensor(16384, (uint16_t)m, z, 1536, &x, &y);
		r = sqrt((double)x * x + (double)y * y);
		if (fabs(r - ref) > worst)
			worst = fabs(r - ref);
		CHECK(x >= lx - 2);
		lx = x;
	}
	CHECK(worst < 40);	/* 0.12 % of full scale */
}

static void test_calibrate(void)
{
	struct stick_cal c = {
		.cx = 100, .cy = -200,
		.min_x = -29900, .max_x = 30100, .min_y = -30200, .max_y = 29800,
		.deadzone = 3277,
	};
	int16_t x, y;
	double r;

	stick_calibrate(&c, 100, -200, &x, &y);
	CHECK_EQ(x, 0);
	CHECK_EQ(y, 0);
	/* Just inside the deadzone (10 % = 3000 raw here). */
	stick_calibrate(&c, 100 + 2900, -200, &x, &y);
	CHECK_EQ(x, 0);
	CHECK_EQ(y, 0);
	/* Just outside: small, not a jump. */
	stick_calibrate(&c, 100 + 3100, -200, &x, &y);
	CHECK(x > 0 && x < 400 && y == 0);
	/* Ends of the axes. */
	stick_calibrate(&c, 30100, -200, &x, &y);
	CHECK(x >= 32766 && y == 0);
	stick_calibrate(&c, 100, -30200, &x, &y);
	CHECK(x == 0 && y <= -32766);
	/* Beyond the calibrated range: clamped. */
	stick_calibrate(&c, 32767, -200, &x, &y);
	CHECK_EQ(x, 32767);
	/* Corner: saturates on the unit circle, direction kept. */
	stick_calibrate(&c, 30100, 29800, &x, &y);
	r = sqrt((double)x * x + (double)y * y);
	CHECK(r > 32700 && r <= 32768);
	CHECK(abs(x - y) <= 1);
	/* Half way along the diagonal maps inside. */
	stick_calibrate(&c, 100 + 15000, -200 + 15000, &x, &y);
	r = sqrt((double)x * x + (double)y * y);
	CHECK(r > 20000 && r < 32767);
}

static void test_trigger(void)
{
	struct trigger_cal t = { .rest = 23680, .pressed = 0,
				 .press_th = 16384, .release_th = 12288 };
	struct trigger_cal inv = { .rest = 100, .pressed = 40000,
				   .press_th = 16384, .release_th = 12288 };

	CHECK_EQ(trigger_calibrate(&t, 23680), 0);
	CHECK_EQ(trigger_calibrate(&t, 30000), 0);
	CHECK_EQ(trigger_calibrate(&t, 0), 32767);
	CHECK(abs(trigger_calibrate(&t, 11840) - 16383) <= 1);
	CHECK_EQ(trigger_calibrate(&inv, 100), 0);
	CHECK_EQ(trigger_calibrate(&inv, 65535), 32767);
	CHECK(trigger_calibrate(&inv, 20050) > 16000);

	CHECK(!trigger_digital(&t, 16383, 0));
	CHECK(trigger_digital(&t, 16384, 0));
	CHECK(trigger_digital(&t, 12289, 1));
	CHECK(!trigger_digital(&t, 12288, 1));
}

static void test_filters(void)
{
	struct iir f = { 0 };
	struct debounce d = { 0 };
	struct range rg;
	int i;
	int32_t y = 0;

	CHECK_EQ(iir_update(&f, 1000, 2), 1000);	/* primes */
	for (i = 0; i < 100; i++)
		y = iir_update(&f, -5, 2);
	CHECK_EQ(y, -5);
	CHECK_EQ(iir_update(&f, 777, 0), 777);

	CHECK(!axis_changed(10, 0, 48));
	CHECK(axis_changed(0, 10, 48));		/* back to exact centre */
	CHECK(axis_changed(100, 0, 48));
	CHECK(axis_changed(32767, 32760, 48));	/* reaches the end */
	CHECK(!axis_changed(5, 5, 0));
	CHECK(axis_changed(6, 5, 0));

	/* Eager: an edge is taken at once, then bounce is ignored for
	 * lock_ticks samples. */
	CHECK_EQ(debounce_update(&d, 0x0001, 3), 0x0001);
	CHECK_EQ(d.stable, 0x0001);
	CHECK_EQ(debounce_update(&d, 0x0000, 3), 0);
	CHECK_EQ(debounce_update(&d, 0x0001, 3), 0);
	CHECK_EQ(debounce_update(&d, 0x0000, 3), 0);
	CHECK_EQ(d.stable, 0x0001);
	CHECK_EQ(debounce_update(&d, 0x0000, 3), 0x0001);	/* real release */
	CHECK_EQ(d.stable, 0);
	/* Other inputs are independent of a locked one. */
	CHECK_EQ(debounce_update(&d, 0x8000, 3), 0x8000);
	/* lock 0: every change passes. */
	CHECK_EQ(debounce_update(&d, 0x0000, 0), 0);	/* bit 15 locked */
	d = (struct debounce){ 0 };
	CHECK_EQ(debounce_update(&d, 0x0002, 0), 0x0002);
	CHECK_EQ(debounce_update(&d, 0x0000, 0), 0x0002);

	range_reset(&rg);
	CHECK(rg.min > rg.max);
	range_add(&rg, -3);
	range_add(&rg, 40000);
	CHECK_EQ(rg.min, -3);
	CHECK_EQ(rg.max, 40000);
}

void test_stickmath(void)
{
	test_isqrt();
	test_sin();
	test_from_sensor();
	test_calibrate();
	test_trigger();
	test_filters();
}
