// SPDX-License-Identifier: BSD-3-Clause
/*
 * Protocol layer. Received bytes go through two decoders in the link
 * interrupt:
 *  - the legacy decoder, for the stock commands kept for the update path:
 *    GET_APP_SIZE and GET_VERSION are answered and UPGRADE (0xE9) enters
 *    the bootloader right there, so they work whatever the main loop is
 *    doing; SET_TRANSMIT_STATE is accepted and ignored. Everything else is
 *    dropped.
 *  - the TGP decoder; complete frames go to a two-slot mailbox that the
 *    main loop drains with cmd_poll().
 */
#include <string.h>

#include "analog.h"
#include "app.h"
#include "board.h"
#include "cortex_m23.h"
#include "input.h"
#include "link.h"
#include "proto.h"
#include "sensors.h"
#include "system.h"

#define barrier() __asm volatile("" ::: "memory")

static struct tgp_decoder dec;
static struct legacy_decoder ldec;

static struct tgp_frame mbox[2];
static volatile uint8_t mbox_full[2];
static uint8_t mbox_w, mbox_r;

volatile uint8_t host_seen;
static uint32_t rx_frames;
static uint16_t rx_dropped;
static uint8_t evt_seq;

enum { BAUD_IDLE, BAUD_DRAIN, BAUD_COMMIT };
static volatile uint8_t baud_state;
static volatile uint8_t baud_frame_seen;
static uint32_t baud_new;
static uint32_t baud_t0;

/*
 * Line errors counted when the last valid frame arrived. A host that talks
 * at 115200 while the link runs faster (stock Android after ThorOS, with the
 * MCU still powered) only produces framing errors: after a few of them with
 * no valid frame in between, the link goes back to 115200 and streaming
 * stops, so the stock software can update the MCU.
 */
#define FAST_LINK_MAX_ERRORS 4
static volatile uint16_t errs_at_frame;

void cmd_init(void)
{
	tgp_decoder_init(&dec);
	legacy_decoder_init(&ldec);
}

/* ---- legacy path (interrupt context) ---------------------------------- */

static void legacy_version_reply(uint8_t seq)
{
	uint8_t data[1 + 4 + TGP_DESC_VERSION_LEN];
	uint8_t out[LEGACY_HDR_LEN + sizeof(data) + 1];
	uint8_t bl = bootloader_major();
	size_t n = 0, i;

	data[n++] = LEGACY_CMD_GET_VERSION;
	data[n++] = 'V';
	data[n++] = (uint8_t)('0' + bl / 10);
	data[n++] = (uint8_t)('0' + bl % 10);
	data[n++] = '.';
	for (i = 0; i < TGP_DESC_VERSION_LEN && fw_desc.version[i]; i++)
		data[n++] = (uint8_t)fw_desc.version[i];
	n = legacy_encode(out, seq, LEGACY_TYPE_CMD, data, n);
	link_send(out, n, 0);
}

/*
 * The stock software starts with GET_APP_SIZE and only asks for the
 * version once it is answered: same reply as the stock firmware, the
 * application area in KB.
 */
static void legacy_app_size_reply(uint8_t seq)
{
	uint8_t data[2] = { LEGACY_CMD_GET_APP_SIZE, APP_MAX_SIZE / 1024 };
	uint8_t out[LEGACY_HDR_LEN + sizeof(data) + 1];
	size_t n = legacy_encode(out, seq, LEGACY_TYPE_CMD, data, sizeof(data));

	link_send(out, n, 0);
}

static void legacy_frame(const struct legacy_frame *f)
{
	if (f->type != LEGACY_TYPE_CMD || f->len < 1)
		return;
	switch (f->data[0]) {
	case LEGACY_CMD_GET_APP_SIZE:
		legacy_app_size_reply(f->seq);
		break;
	case LEGACY_CMD_GET_VERSION:
		legacy_version_reply(f->seq);
		break;
	case LEGACY_CMD_UPGRADE:
		enter_bootloader();
	case LEGACY_CMD_SET_TRANSMIT:
	default:
		break;
	}
}

void link_rx_byte(uint8_t b)
{
	if (legacy_decode(&ldec, b)) {
		host_seen = 1;
		errs_at_frame = link_stats.line_errors;
		legacy_frame(&ldec.frame);
	}

	if (!tgp_decode(&dec, b))
		return;
	host_seen = 1;
	errs_at_frame = link_stats.line_errors;
	rx_frames++;
	if (baud_state == BAUD_COMMIT)
		baud_frame_seen = 1;
	if (mbox_full[mbox_w]) {
		if (rx_dropped < UINT16_MAX)
			rx_dropped++;
		return;
	}
	memcpy(&mbox[mbox_w], &dec.frame, TGP_HDR_LEN - 2 + dec.frame.len);
	barrier();
	mbox_full[mbox_w] = 1;
	mbox_w ^= 1;
}

/* ---- responses and events (thread context) ----------------------------- */

static uint8_t rsp[TGP_MAX_PAYLOAD];

static int reply(const struct tgp_frame *req, size_t len)
{
	uint8_t out[TGP_MAX_FRAME];
	size_t n = tgp_encode(out, req->seq, (uint8_t)(req->type | TGP_RESPONSE),
			      rsp, len);

	return link_send(out, n, 0);
}

static int reply_status(const struct tgp_frame *req, uint8_t status)
{
	rsp[0] = status;
	return reply(req, 1);
}

int event_send(uint8_t type, const void *payload, size_t len)
{
	uint8_t out[TGP_MAX_FRAME];
	size_t n;

	if (baud_state != BAUD_IDLE)
		return 0;
	n = tgp_encode(out, evt_seq, type, payload, len);
	if (!link_send(out, n, LINK_TX_RESERVE))
		return 0;
	evt_seq++;
	return 1;
}

uint8_t hello_flags(void)
{
	uint8_t f = 0;

	if (app.safe_mode)
		f |= TGP_HELLO_SAFE_MODE;
	if (boot.image_crc_ok)
		f |= TGP_HELLO_IMAGE_CRC_OK;
	if (boot.hxtal_ok)
		f |= TGP_HELLO_HXTAL;
	return f;
}

void health_fill(struct tgp_health *h)
{
	memset(h, 0, sizeof(*h));
	h->uptime_ms = time_ms();
	h->tx_frames = link_stats.tx_frames;
	h->rx_frames = rx_frames;
	h->rx_crc_errors = (uint16_t)(dec.crc_errors > UINT16_MAX ? UINT16_MAX :
				      dec.crc_errors);
	h->rx_line_errors = link_stats.line_errors;
	h->rx_dropped = rx_dropped;
	h->tx_dropped = input_stats.tx_dropped;
	h->i2c_errors[0] = sensor_stats.i2c_errors[0];
	h->i2c_errors[1] = sensor_stats.i2c_errors[1];
	h->sensor_reinits[0] = sensor_stats.reinits[0];
	h->sensor_reinits[1] = sensor_stats.reinits[1];
	h->sensor_state[0] = sensor_stats.state[0];
	h->sensor_state[1] = sensor_stats.state[1];
	h->stick_rate = app.stick_rate;
	h->report_rate = app.report_rate;
	h->adc_rate = app.adc_rate;
	h->stack_free = (uint16_t)stack_free();
	h->flags = hello_flags();
}

static int do_hello(const struct tgp_frame *req)
{
	struct tgp_hello_rsp *h = (struct tgp_hello_rsp *)rsp;
	uint32_t density = DEVSIG_DENSITY;

	memset(h, 0, sizeof(*h));
	h->status = TGP_OK;
	h->proto_major = TGP_PROTO_MAJOR;
	h->proto_minor = TGP_PROTO_MINOR;
	h->fw_major = fw_desc.fw_major;
	h->fw_minor = fw_desc.fw_minor;
	h->fw_patch = fw_desc.fw_patch;
	h->bl_major = bootloader_major();
	h->flags = hello_flags();
	h->caps = TGP_CAP_BAUD_SWITCH | TGP_CAP_FIXED_RATE | TGP_CAP_RAW |
		  TGP_CAP_HEALTH;
	h->image_crc = boot.image_crc;
	h->image_crc_calc = boot.image_crc_calc;
	h->flash_kb = (uint16_t)density;
	h->sram_kb = (uint16_t)(density >> 16);
	memcpy(h->uid, (const void *)DEVSIG_UID_BASE, sizeof(h->uid));
	h->reset_cause = boot.reset_cause;
	h->boot_failures = boot.boot_failures;
	h->sensor_init[0] = sensor_stats.init_status[0];
	h->sensor_init[1] = sensor_stats.init_status[1];
	h->fault_pc = boot.fault_pc;
	h->fault_lr = boot.fault_lr;
	h->max_payload = TGP_MAX_PAYLOAD;
	h->boot_count = boot.boot_count;
	return reply(req, sizeof(*h));
}

static int do_set_param(const struct tgp_frame *req)
{
	struct tgp_param p[TGP_MAX_PARAMS_PER_FRAME];
	unsigned int n = req->len ? req->payload[0] : 0;
	uint32_t changed = 0;
	uint8_t bad = 0;
	int st;

	if (!req->len || n > TGP_MAX_PARAMS_PER_FRAME ||
	    req->len != 1 + n * sizeof(struct tgp_param))
		return reply_status(req, TGP_ERR_LENGTH);
	memcpy(p, &req->payload[1], n * sizeof(struct tgp_param));
	st = config_set(&cfg, p, n, &bad, &changed);
	if (st != TGP_OK) {
		rsp[0] = (uint8_t)st;
		rsp[1] = bad;
		return reply(req, 2);
	}
	app.pending |= changed;
	return reply_status(req, TGP_OK);
}

static int do_get_raw(const struct tgp_frame *req)
{
	struct tgp_raw_rsp *r = (struct tgp_raw_rsp *)rsp;
	uint8_t flags = req->len ? req->payload[0] : 0;

	if (req->len > 1)
		return reply_status(req, TGP_ERR_LENGTH);
	memset(r, 0, sizeof(*r));
	r->status = TGP_OK;
	input_fill_raw(r, flags & TGP_RAW_RESET_RANGE);
	return reply(req, sizeof(*r));
}

static int do_set_baud(const struct tgp_frame *req)
{
	uint32_t baud;

	if (req->len != 4)
		return reply_status(req, TGP_ERR_LENGTH);
	memcpy(&baud, req->payload, 4);
	if (!link_baud_ok(baud)) {
		rsp[0] = TGP_ERR_RANGE;
		rsp[1] = 0;
		return reply(req, 2);
	}
	if (!reply_status(req, TGP_OK))
		return 0;
	/* Switch once the response is out; events wait meanwhile. */
	baud_new = baud;
	baud_state = BAUD_DRAIN;
	return 1;
}

static int do_ping(const struct tgp_frame *req)
{
	size_t n = req->len;

	if (n > TGP_MAX_PAYLOAD - 1)
		n = TGP_MAX_PAYLOAD - 1;
	rsp[0] = TGP_OK;
	memcpy(&rsp[1], req->payload, n);
	return reply(req, 1 + n);
}

static int dispatch(const struct tgp_frame *req)
{
	switch (req->type) {
	case TGP_CMD_HELLO:
		return do_hello(req);
	case TGP_CMD_SET_PARAM:
		return do_set_param(req);
	case TGP_CMD_GET_RAW:
		return do_get_raw(req);
	case TGP_CMD_SET_BAUD:
		return do_set_baud(req);
	case TGP_CMD_PING:
		return do_ping(req);
	default:
		if (req->type & TGP_RESPONSE)
			return 1;	/* not a request: ignore */
		return reply_status(req, TGP_ERR_UNKNOWN_CMD);
	}
}

static void baud_poll(void)
{
	switch (baud_state) {
	case BAUD_DRAIN:
		if (!link_tx_idle())
			return;
		baud_frame_seen = 0;
		link_set_baud(baud_new);
		baud_t0 = time_ms();
		baud_state = BAUD_COMMIT;
		break;
	case BAUD_COMMIT:
		if (baud_frame_seen) {
			baud_state = BAUD_IDLE;
		} else if (time_ms() - baud_t0 > TGP_BAUD_COMMIT_MS) {
			link_set_baud(TGP_BAUD_DEFAULT);
			baud_state = BAUD_IDLE;
		}
		break;
	default:
		if (link_baud() != TGP_BAUD_DEFAULT &&
		    (uint16_t)(link_stats.line_errors - errs_at_frame) >=
		    FAST_LINK_MAX_ERRORS) {
			__disable_irq();
			errs_at_frame = link_stats.line_errors;
			__enable_irq();
			link_set_baud(TGP_BAUD_DEFAULT);
			cfg.stream_enable = 0;
			cfg.health_interval_ms = 0;
			__disable_irq();
			app.pending |= CFG_CHANGED_STREAM;
			__enable_irq();
		}
		break;
	}
}

void cmd_poll(void)
{
	baud_poll();
	/* One request per call; a request whose response does not fit in
	 * the TX ring yet stays in the mailbox. A SET_BAUD response must
	 * drain before anything else is answered. */
	if (baud_state == BAUD_DRAIN || !mbox_full[mbox_r])
		return;
	barrier();
	if (!dispatch(&mbox[mbox_r]))
		return;
	barrier();
	mbox_full[mbox_r] = 0;
	mbox_r ^= 1;
}
