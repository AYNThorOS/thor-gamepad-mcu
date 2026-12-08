// SPDX-License-Identifier: BSD-3-Clause
#include <string.h>

#include "config.h"
#include "test.h"

static int set1(struct config *c, uint8_t id, int32_t v, uint8_t *bad,
		uint32_t *chg)
{
	struct tgp_param p = { .id = id, .value = v };

	return config_set(c, &p, 1, bad, chg);
}

void test_config(void)
{
	struct config c, ref;
	struct tgp_param p[3];
	uint32_t chg = 0;
	uint8_t bad = 0;
	int32_t v;
	unsigned int id, known = 0;

	config_defaults(&c);
	/* The defaults pass the cross checks. */
	CHECK_EQ(config_set(&c, p, 0, &bad, &chg), TGP_OK);
	CHECK_EQ(chg, 0);
	/* Nothing is sent unsolicited by default (stock driver rollback). */
	CHECK_EQ(c.stream_enable, 0);
	CHECK_EQ(c.health_interval_ms, 0);

	for (id = 0; id < 256; id++)
		if (config_get(&c, (uint8_t)id, &v) == TGP_OK)
			known++;
	CHECK_EQ(known, 15 + 14 + 8);
	CHECK_EQ(config_get(&c, 0x99, &v), TGP_ERR_UNKNOWN_PARAM);

	/* Health: off or at least 100 ms. */
	p[0] = (struct tgp_param){ TGP_P_HEALTH_INTERVAL_MS, 50 };
	CHECK_EQ(config_set(&c, p, 1, &bad, &chg), TGP_ERR_INCONSISTENT);
	CHECK_EQ(bad, TGP_P_HEALTH_INTERVAL_MS);
	p[0] = (struct tgp_param){ TGP_P_HEALTH_INTERVAL_MS, 100 };
	CHECK_EQ(config_set(&c, p, 1, &bad, &chg), TGP_OK);
	p[0] = (struct tgp_param){ TGP_P_HEALTH_INTERVAL_MS, 0 };
	CHECK_EQ(config_set(&c, p, 1, &bad, &chg), TGP_OK);

	/* Interval rounding and change flags. */
	p[0] = (struct tgp_param){ TGP_P_STREAM_ENABLE, 1 };
	p[1] = (struct tgp_param){ TGP_P_REPORT_INTERVAL_US, 1100 };
	CHECK_EQ(config_set(&c, p, 2, &bad, &chg), TGP_OK);
	CHECK_EQ(c.report_interval_us, 1000);
	CHECK_EQ(chg, CFG_CHANGED_STREAM | CFG_CHANGED_REPORT);
	CHECK_EQ(set1(&c, TGP_P_STREAM_ENABLE, 1, &bad, &chg), TGP_OK);
	CHECK_EQ(chg, 0);

	/* Range errors name the parameter and change nothing. */
	ref = c;
	CHECK_EQ(set1(&c, TGP_P_I2C_KHZ, 300, &bad, &chg), TGP_ERR_RANGE);
	CHECK_EQ(bad, TGP_P_I2C_KHZ);
	CHECK(!memcmp(&c, &ref, sizeof(c)));
	CHECK_EQ(set1(&c, 0x99, 0, &bad, &chg), TGP_ERR_UNKNOWN_PARAM);
	CHECK_EQ(bad, 0x99);

	/* Atomic: a valid change next to an invalid one is not applied. */
	p[0] = (struct tgp_param){ TGP_P_I2C_KHZ, 100 };
	p[1] = (struct tgp_param){ TGP_P_ADC_SAMPLE_TIME, 9 };
	CHECK_EQ(config_set(&c, p, 2, &bad, &chg), TGP_ERR_RANGE);
	CHECK_EQ(bad, TGP_P_ADC_SAMPLE_TIME);
	CHECK(!memcmp(&c, &ref, sizeof(c)));

	/* Cross checks report the first id of the group. */
	CHECK_EQ(set1(&c, TGP_P_STICK_BASE + 8 + TGP_SP_MIN_X, 0, &bad, &chg),
		 TGP_ERR_INCONSISTENT);
	CHECK_EQ(bad, TGP_P_STICK_BASE + 8);
	CHECK_EQ(set1(&c, TGP_P_TRIGGER_BASE + TGP_TP_RELEASE_THRESHOLD, 16384,
		      &bad, &chg), TGP_ERR_INCONSISTENT);
	CHECK_EQ(bad, TGP_P_TRIGGER_BASE + TGP_TP_PRESS_THRESHOLD);
	CHECK_EQ(set1(&c, TGP_P_TRIGGER_BASE + 4 + TGP_TP_PRESSED, 1480 * 16 - 100,
		      &bad, &chg), TGP_ERR_INCONSISTENT);
	CHECK(!memcmp(&c, &ref, sizeof(c)));

	/* A whole calibration moved in one request passes even though the
	 * intermediate states would not. */
	p[0] = (struct tgp_param){ TGP_P_STICK_BASE + TGP_SP_CENTER_X, 20000 };
	p[1] = (struct tgp_param){ TGP_P_STICK_BASE + TGP_SP_MIN_X, 15000 };
	p[2] = (struct tgp_param){ TGP_P_STICK_BASE + TGP_SP_MAX_X, 32000 };
	CHECK_EQ(config_set(&c, p, 3, &bad, &chg), TGP_OK);
	CHECK_EQ(chg, CFG_CHANGED_CAL);
	/* Inverted trigger (pressed reads higher) is allowed. */
	p[0] = (struct tgp_param){ TGP_P_TRIGGER_BASE + TGP_TP_REST, 100 };
	p[1] = (struct tgp_param){ TGP_P_TRIGGER_BASE + TGP_TP_PRESSED, 40000 };
	CHECK_EQ(config_set(&c, p, 2, &bad, &chg), TGP_OK);
}
