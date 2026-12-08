/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Frame codecs: TGP framing (CRC-16) and the legacy stock framing (XOR),
 * as byte-at-a-time decoders. Pure C, no hardware access: also built into
 * the host unit tests.
 */
#ifndef PROTO_H
#define PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "tgp_proto.h"

uint16_t crc16_mcrf4xx(uint16_t crc, const uint8_t *buf, size_t len);

/* Builds a frame into out (>= TGP_OVERHEAD + len bytes). Returns its size. */
size_t tgp_encode(uint8_t *out, uint8_t seq, uint8_t type,
		  const void *payload, size_t len);

struct tgp_frame {
	uint8_t seq;
	uint8_t type;
	uint8_t len;
	uint8_t payload[TGP_MAX_PAYLOAD];
};

struct tgp_decoder {
	uint8_t state;
	uint8_t pos;
	uint16_t crc;
	uint16_t rx_crc;
	uint32_t crc_errors;
	struct tgp_frame frame;
};

void tgp_decoder_init(struct tgp_decoder *d);
/* Returns 1 when byte b completed a valid frame, available in d->frame
 * until the next call. */
int tgp_decode(struct tgp_decoder *d, uint8_t b);

/*
 * Legacy decoder: only keeps the first LEGACY_KEEP payload bytes, which is
 * all the commands the application handles need; longer frames are checked
 * and reported with their length.
 */
#define LEGACY_KEEP 8

struct legacy_frame {
	uint8_t seq;
	uint8_t type;
	uint16_t len;
	uint8_t data[LEGACY_KEEP];
};

struct legacy_decoder {
	uint8_t state;
	uint8_t xor;
	uint16_t pos;
	uint32_t errors;
	struct legacy_frame frame;
};

void legacy_decoder_init(struct legacy_decoder *d);
int legacy_decode(struct legacy_decoder *d, uint8_t b);
size_t legacy_encode(uint8_t *out, uint8_t seq, uint8_t type,
		     const uint8_t *data, size_t len);

#define LEGACY_MAX_LEN 300	/* longer frames are rejected while parsing */

#endif /* PROTO_H */
