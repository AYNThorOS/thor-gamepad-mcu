// SPDX-License-Identifier: BSD-3-Clause
#include <string.h>

#include "proto.h"

/* Nibble table for the reflected polynomial 0x8408 (0x1021 reversed). */
static const uint16_t crc16_nibble[16] = {
	0x0000, 0x1081, 0x2102, 0x3183, 0x4204, 0x5285, 0x6306, 0x7387,
	0x8408, 0x9489, 0xA50A, 0xB58B, 0xC60C, 0xD68D, 0xE70E, 0xF78F,
};

uint16_t crc16_mcrf4xx(uint16_t crc, const uint8_t *buf, size_t len)
{
	while (len--) {
		crc ^= *buf++;
		crc = (crc >> 4) ^ crc16_nibble[crc & 0xF];
		crc = (crc >> 4) ^ crc16_nibble[crc & 0xF];
	}
	return crc;
}

size_t tgp_encode(uint8_t *out, uint8_t seq, uint8_t type,
		  const void *payload, size_t len)
{
	uint16_t crc;

	out[0] = TGP_SYNC0;
	out[1] = TGP_SYNC1;
	out[2] = (uint8_t)len;
	out[3] = seq;
	out[4] = type;
	if (len)
		memcpy(&out[TGP_HDR_LEN], payload, len);
	crc = crc16_mcrf4xx(0xFFFF, &out[2], 3 + len);
	out[TGP_HDR_LEN + len] = (uint8_t)crc;
	out[TGP_HDR_LEN + len + 1] = (uint8_t)(crc >> 8);
	return TGP_OVERHEAD + len;
}

enum {
	TS_SYNC0, TS_SYNC1, TS_LEN, TS_SEQ, TS_TYPE, TS_PAYLOAD, TS_CRC0, TS_CRC1,
};

void tgp_decoder_init(struct tgp_decoder *d)
{
	memset(d, 0, sizeof(*d));
}

int tgp_decode(struct tgp_decoder *d, uint8_t b)
{
	switch (d->state) {
	case TS_SYNC0:
		if (b == TGP_SYNC0)
			d->state = TS_SYNC1;
		return 0;
	case TS_SYNC1:
		/* A repeated SYNC0 may be the real start of a frame. */
		d->state = b == TGP_SYNC1 ? TS_LEN : b == TGP_SYNC0 ? TS_SYNC1 : TS_SYNC0;
		return 0;
	case TS_LEN:
		if (b > TGP_MAX_PAYLOAD) {
			d->state = TS_SYNC0;
			return 0;
		}
		d->frame.len = b;
		d->crc = crc16_mcrf4xx(0xFFFF, &b, 1);
		d->state = TS_SEQ;
		return 0;
	case TS_SEQ:
		d->frame.seq = b;
		d->crc = crc16_mcrf4xx(d->crc, &b, 1);
		d->state = TS_TYPE;
		return 0;
	case TS_TYPE:
		d->frame.type = b;
		d->crc = crc16_mcrf4xx(d->crc, &b, 1);
		d->pos = 0;
		d->state = d->frame.len ? TS_PAYLOAD : TS_CRC0;
		return 0;
	case TS_PAYLOAD:
		d->frame.payload[d->pos++] = b;
		d->crc = crc16_mcrf4xx(d->crc, &b, 1);
		if (d->pos == d->frame.len)
			d->state = TS_CRC0;
		return 0;
	case TS_CRC0:
		d->rx_crc = b;
		d->state = TS_CRC1;
		return 0;
	case TS_CRC1:
	default:
		d->state = TS_SYNC0;
		d->rx_crc |= (uint16_t)b << 8;
		if (d->rx_crc != d->crc) {
			d->crc_errors++;
			return 0;
		}
		return 1;
	}
}

/* Legacy: A5 D3 5A 3D | seq | type | len16 LE | data[len] | xor(seq..data) */
static const uint8_t legacy_magic[4] = { 0xA5, 0xD3, 0x5A, 0x3D };

enum { LS_MAGIC = 0, LS_SEQ = 4, LS_TYPE, LS_LEN0, LS_LEN1, LS_DATA, LS_XOR };

void legacy_decoder_init(struct legacy_decoder *d)
{
	memset(d, 0, sizeof(*d));
}

int legacy_decode(struct legacy_decoder *d, uint8_t b)
{
	if (d->state < LS_SEQ) {
		if (b == legacy_magic[d->state])
			d->state++;
		else
			d->state = b == legacy_magic[0] ? 1 : 0;
		return 0;
	}

	switch (d->state) {
	case LS_SEQ:
		d->frame.seq = b;
		d->xor = b;
		d->state = LS_TYPE;
		return 0;
	case LS_TYPE:
		d->frame.type = b;
		d->xor ^= b;
		d->state = LS_LEN0;
		return 0;
	case LS_LEN0:
		d->frame.len = b;
		d->xor ^= b;
		d->state = LS_LEN1;
		return 0;
	case LS_LEN1:
		d->frame.len |= (uint16_t)b << 8;
		d->xor ^= b;
		if (d->frame.len > LEGACY_MAX_LEN) {
			d->errors++;
			d->state = LS_MAGIC;
			return 0;
		}
		d->pos = 0;
		d->state = d->frame.len ? LS_DATA : LS_XOR;
		return 0;
	case LS_DATA:
		if (d->pos < LEGACY_KEEP)
			d->frame.data[d->pos] = b;
		d->pos++;
		d->xor ^= b;
		if (d->pos == d->frame.len)
			d->state = LS_XOR;
		return 0;
	case LS_XOR:
	default:
		d->state = LS_MAGIC;
		if (b != d->xor) {
			d->errors++;
			return 0;
		}
		return 1;
	}
}

size_t legacy_encode(uint8_t *out, uint8_t seq, uint8_t type,
		     const uint8_t *data, size_t len)
{
	uint8_t x;
	size_t i;

	memcpy(out, legacy_magic, 4);
	out[4] = seq;
	out[5] = type;
	out[6] = (uint8_t)len;
	out[7] = (uint8_t)(len >> 8);
	memcpy(&out[8], data, len);
	x = 0;
	for (i = 4; i < 8 + len; i++)
		x ^= out[i];
	out[8 + len] = x;
	return 9 + len;
}
