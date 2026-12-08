// SPDX-License-Identifier: BSD-3-Clause
#include <string.h>

#include "proto.h"
#include "test.h"

static int feed(struct tgp_decoder *d, const uint8_t *buf, size_t len,
		struct tgp_frame *out)
{
	int frames = 0;
	size_t i;

	for (i = 0; i < len; i++) {
		if (tgp_decode(d, buf[i])) {
			frames++;
			if (out)
				*out = d->frame;
		}
	}
	return frames;
}

static void test_crc(void)
{
	static const uint8_t check[] = "123456789";

	/* CRC-16/MCRF4XX check value; Linux crc_ccitt(0xffff, ...) agrees. */
	CHECK_EQ(crc16_mcrf4xx(0xFFFF, check, 9), 0x6F91);
	CHECK_EQ(crc16_mcrf4xx(0xFFFF, check, 0), 0xFFFF);
}

static void test_roundtrip(void)
{
	static const size_t lens[] = { 0, 1, 21, TGP_MAX_PAYLOAD };
	uint8_t payload[TGP_MAX_PAYLOAD], buf[TGP_MAX_FRAME];
	struct tgp_decoder d;
	struct tgp_frame f;
	unsigned int i, k;

	for (k = 0; k < sizeof(payload); k++)
		payload[k] = (uint8_t)(k * 7 + 3);
	for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
		size_t n = tgp_encode(buf, (uint8_t)(0x40 + i), 0x03, payload, lens[i]);

		CHECK_EQ(n, TGP_OVERHEAD + lens[i]);
		tgp_decoder_init(&d);
		memset(&f, 0, sizeof(f));
		CHECK_EQ(feed(&d, buf, n, &f), 1);
		CHECK_EQ(f.len, lens[i]);
		CHECK_EQ(f.seq, 0x40 + i);
		CHECK_EQ(f.type, 0x03);
		CHECK(!memcmp(f.payload, payload, lens[i]));
	}
}

static void test_resync(void)
{
	uint8_t buf[256], frame[TGP_MAX_FRAME];
	static const uint8_t p[3] = { 1, 2, 3 };
	struct tgp_decoder d;
	struct tgp_frame f;
	size_t n, fl;

	fl = tgp_encode(frame, 9, TGP_CMD_PING, p, sizeof(p));

	/* Garbage, a lone SYNC0, a repeated SYNC0, then the frame. */
	n = 0;
	buf[n++] = 0x00;
	buf[n++] = 0xFF;
	buf[n++] = TGP_SYNC0;
	buf[n++] = 0x11;
	buf[n++] = TGP_SYNC0;
	memcpy(&buf[n], frame, fl);
	n += fl;
	tgp_decoder_init(&d);
	CHECK_EQ(feed(&d, buf, n, &f), 1);
	CHECK_EQ(f.seq, 9);

	/* A corrupted frame is rejected and counted; the next one passes. */
	memcpy(buf, frame, fl);
	buf[6] ^= 0x10;
	memcpy(&buf[fl], frame, fl);
	tgp_decoder_init(&d);
	CHECK_EQ(feed(&d, buf, 2 * fl, &f), 1);
	CHECK_EQ(d.crc_errors, 1);

	/* Oversized length is dropped at the length byte. */
	buf[0] = TGP_SYNC0;
	buf[1] = TGP_SYNC1;
	buf[2] = TGP_MAX_PAYLOAD + 1;
	memcpy(&buf[3], frame, fl);
	tgp_decoder_init(&d);
	CHECK_EQ(feed(&d, buf, 3 + fl, &f), 1);
	CHECK_EQ(f.len, 3);
}

static void test_legacy(void)
{
	struct legacy_decoder d;
	struct tgp_decoder td;
	uint8_t buf[64], data[20];
	size_t n, i;
	int got;

	/* The stock driver's GET_VERSION request. */
	data[0] = LEGACY_CMD_GET_VERSION;
	n = legacy_encode(buf, 5, LEGACY_TYPE_CMD, data, 1);
	CHECK_EQ(n, 10);
	CHECK_EQ(buf[0], 0xA5);
	CHECK_EQ(buf[3], 0x3D);
	CHECK_EQ(buf[9], 5 ^ 1 ^ 1 ^ 0 ^ 2);
	legacy_decoder_init(&d);
	tgp_decoder_init(&td);
	got = 0;
	for (i = 0; i < n; i++) {
		got += legacy_decode(&d, buf[i]);
		CHECK(!tgp_decode(&td, buf[i]));
	}
	CHECK_EQ(got, 1);
	CHECK_EQ(d.frame.seq, 5);
	CHECK_EQ(d.frame.type, LEGACY_TYPE_CMD);
	CHECK_EQ(d.frame.len, 1);
	CHECK_EQ(d.frame.data[0], LEGACY_CMD_GET_VERSION);

	/* Longer than kept: checked, first bytes kept. Magic resync after a
	 * stray A5. */
	for (i = 0; i < sizeof(data); i++)
		data[i] = (uint8_t)(0xE9 + i);
	buf[0] = 0xA5;
	n = 1 + legacy_encode(&buf[1], 7, 3, data, sizeof(data));
	legacy_decoder_init(&d);
	got = 0;
	for (i = 0; i < n; i++)
		got += legacy_decode(&d, buf[i]);
	CHECK_EQ(got, 1);
	CHECK_EQ(d.frame.len, sizeof(data));
	CHECK(!memcmp(d.frame.data, data, LEGACY_KEEP));

	/* Bad XOR. */
	buf[n - 1] ^= 1;
	legacy_decoder_init(&d);
	got = 0;
	for (i = 0; i < n; i++)
		got += legacy_decode(&d, buf[i]);
	CHECK_EQ(got, 0);
	CHECK_EQ(d.errors, 1);
}

static void test_layout(void)
{
	/* Wire sizes documented in docs/PROTOCOL.md. */
	CHECK_EQ(sizeof(struct tgp_param), 5);
	CHECK_EQ(sizeof(struct tgp_input), 21);
	CHECK_EQ(sizeof(struct tgp_raw_sensor), 10);
	CHECK_EQ(sizeof(struct tgp_raw_rsp), 63);
	CHECK_EQ(sizeof(struct tgp_health), 39);
	CHECK_EQ(sizeof(struct tgp_hello_rsp), 52);
	CHECK_EQ(sizeof(struct tgp_desc), 56);
	CHECK(1 + TGP_MAX_PARAMS_PER_FRAME * sizeof(struct tgp_param) <= TGP_MAX_PAYLOAD);
}

void test_proto(void)
{
	test_crc();
	test_roundtrip();
	test_resync();
	test_legacy();
	test_layout();
}
