/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Thor gamepad protocol (TGP) v1: wire definitions shared by the firmware and
 * the host unit tests. docs/PROTOCOL.md is the normative description; the
 * Linux driver (kernel/ayn/common-modules/thor-gamepad.c) carries its own
 * copy of these values in kernel style.
 *
 * All multi-byte fields are little-endian. Payload structures are packed.
 */
#ifndef TGP_PROTO_H
#define TGP_PROTO_H

#include <stdint.h>

#define TGP_PROTO_MAJOR		1
#define TGP_PROTO_MINOR		0

/*
 * Frame: SYNC0 SYNC1 LEN SEQ TYPE PAYLOAD[LEN] CRC_LO CRC_HI
 * CRC-16/MCRF4XX (poly 0x1021 reflected, init 0xFFFF, no final XOR) over
 * LEN, SEQ, TYPE and the payload. Linux: crc_ccitt(0xffff, buf, len).
 */
#define TGP_SYNC0		0xC5
#define TGP_SYNC1		0x3A
#define TGP_HDR_LEN		5
#define TGP_CRC_LEN		2
#define TGP_OVERHEAD		(TGP_HDR_LEN + TGP_CRC_LEN)
#define TGP_MAX_PAYLOAD		128
#define TGP_MAX_FRAME		(TGP_OVERHEAD + TGP_MAX_PAYLOAD)

/* Host -> MCU requests. The response has TYPE | TGP_RESPONSE, same SEQ. */
enum tgp_cmd {
	TGP_CMD_HELLO		= 0x01,
	TGP_CMD_SET_PARAM	= 0x03,
	TGP_CMD_GET_RAW		= 0x04,
	TGP_CMD_SET_BAUD	= 0x06,
	TGP_CMD_PING		= 0x07,
};
#define TGP_RESPONSE		0x80

/* MCU -> host unsolicited frames; SEQ counts these frames (mod 256). */
enum tgp_event {
	TGP_EVT_INPUT		= 0xC0,
	TGP_EVT_HEALTH		= 0xC1,
};

/* First payload byte of every response. */
enum tgp_status {
	TGP_OK			= 0,
	TGP_ERR_UNKNOWN_CMD	= 1,
	TGP_ERR_LENGTH		= 2,
	TGP_ERR_UNKNOWN_PARAM	= 3,	/* + u8 offending param id */
	TGP_ERR_RANGE		= 4,	/* + u8 offending param id */
	TGP_ERR_INCONSISTENT	= 5,	/* + u8 first param id of the group */
	TGP_ERR_BUSY		= 6,
	TGP_ERR_IO		= 7,
	TGP_ERR_STATE		= 8,
};

/* Capability bits in the HELLO response. */
#define TGP_CAP_BAUD_SWITCH	(1u << 0)
#define TGP_CAP_FIXED_RATE	(1u << 1)
#define TGP_CAP_RAW		(1u << 2)
#define TGP_CAP_HEALTH		(1u << 4)

/* HELLO flags. */
#define TGP_HELLO_SAFE_MODE	(1u << 0)	/* sensors and ADC not started */
#define TGP_HELLO_IMAGE_CRC_OK	(1u << 1)
#define TGP_HELLO_HXTAL		(1u << 2)	/* 0: running from IRC8M */

/* Reset cause bits in HELLO/HEALTH (copied from RCU_RSTSCK[31:25]). */
#define TGP_RST_OBL		(1u << 0)
#define TGP_RST_PIN		(1u << 1)
#define TGP_RST_POWER		(1u << 2)
#define TGP_RST_SOFTWARE	(1u << 3)
#define TGP_RST_FWDGT		(1u << 4)
#define TGP_RST_WWDGT		(1u << 5)
#define TGP_RST_LOWPOWER	(1u << 6)
#define TGP_RST_FAULT		(1u << 7)	/* software reset after a fault */

struct tgp_hello_req {
	uint8_t host_major;
	uint8_t host_minor;
} __attribute__((packed));

struct tgp_hello_rsp {
	uint8_t status;
	uint8_t proto_major;
	uint8_t proto_minor;
	uint8_t fw_major;
	uint8_t fw_minor;
	uint8_t fw_patch;
	uint8_t bl_major;		/* word at 0x08002404 */
	uint8_t flags;			/* TGP_HELLO_* */
	uint32_t caps;			/* TGP_CAP_* */
	uint32_t image_crc;		/* CRC-32 trailer stored in flash */
	uint32_t image_crc_calc;	/* CRC-32 computed at boot */
	uint16_t flash_kb;
	uint16_t sram_kb;
	uint8_t uid[12];
	uint8_t reset_cause;		/* TGP_RST_* */
	uint8_t boot_failures;
	uint8_t sensor_init[2];		/* KTH57xx status byte after start, 0 = failed */
	uint32_t fault_pc;		/* last fault, 0 if none */
	uint32_t fault_lr;
	uint16_t max_payload;
	uint16_t boot_count;		/* boots since power-on (reset-surviving RAM) */
} __attribute__((packed));

/* GET_PARAM: u8 count, u8 id[count]; rsp: status, count x {u8 id, s32 value}.
 * SET_PARAM: u8 count, count x {u8 id, s32 value}; rsp: status [, u8 id].
 * SET_PARAM is atomic: all values are applied or none. */
#define TGP_MAX_PARAMS_PER_FRAME 24

struct tgp_param {
	uint8_t id;
	int32_t value;
} __attribute__((packed));

enum tgp_param_id {
	/* Reporting */
	TGP_P_STREAM_ENABLE		= 0x01,	/* 0/1 */
	TGP_P_REPORT_MODE		= 0x02,	/* 0 on change, 1 fixed rate */
	TGP_P_REPORT_INTERVAL_US	= 0x03,	/* period (fixed) or minimum spacing (on change) */
	TGP_P_HEALTH_INTERVAL_MS	= 0x04,	/* 0 off */
	TGP_P_INPUT_MASK		= 0x05,	/* TGP_IN_* bits that are reported */
	/* Sampling and filtering */
	TGP_P_STICK_INTERVAL_US		= 0x10,
	TGP_P_I2C_KHZ			= 0x11,
	TGP_P_TILT_GAIN_Q8		= 0x12,
	TGP_P_STICK_FILTER_SHIFT	= 0x13,
	TGP_P_STICK_HYSTERESIS		= 0x14,
	TGP_P_KEY_DEBOUNCE_US		= 0x15,
	TGP_P_ADC_OVERSAMPLE_LOG2	= 0x16,
	TGP_P_ADC_SAMPLE_TIME		= 0x17,
	TGP_P_TRIGGER_FILTER_SHIFT	= 0x18,
	TGP_P_TRIGGER_HYSTERESIS	= 0x19,
	/* Stick calibration, left at 0x40, right at 0x48 */
	TGP_P_STICK_BASE		= 0x40,
	/* Trigger calibration, left at 0x50, right at 0x54 */
	TGP_P_TRIGGER_BASE		= 0x50,
};

enum tgp_stick_param {		/* offsets from TGP_P_STICK_BASE + 8 * stick */
	TGP_SP_CENTER_X		= 0,
	TGP_SP_CENTER_Y		= 1,
	TGP_SP_MIN_X		= 2,
	TGP_SP_MAX_X		= 3,
	TGP_SP_MIN_Y		= 4,
	TGP_SP_MAX_Y		= 5,
	TGP_SP_DEADZONE		= 6,	/* Q15 of full radius */
	TGP_SP_COUNT		= 7,
};

enum tgp_trigger_param {	/* offsets from TGP_P_TRIGGER_BASE + 4 * trigger */
	TGP_TP_REST		= 0,	/* raw (12.4) at rest: output 0 */
	TGP_TP_PRESSED		= 1,	/* raw (12.4) fully pressed: output 32767 */
	TGP_TP_PRESS_THRESHOLD	= 2,	/* digital press at output >= this */
	TGP_TP_RELEASE_THRESHOLD = 3,	/* digital release at output <= this */
	TGP_TP_COUNT		= 4,
};

/*
 * Input bits. In TGP_EVT_INPUT.buttons, bits 16/17 are the digital state of
 * the triggers. In TGP_P_INPUT_MASK, bits 16/17 enable a whole trigger
 * (analog and digital) and bits 18/19 a whole stick; a masked input reads as
 * released / centred and never causes a report.
 */
enum tgp_input_bit {
	TGP_IN_UP = 0, TGP_IN_DOWN, TGP_IN_LEFT, TGP_IN_RIGHT,
	TGP_IN_X, TGP_IN_Y, TGP_IN_A, TGP_IN_B,
	TGP_IN_L1, TGP_IN_R1, TGP_IN_SELECT, TGP_IN_START,
	TGP_IN_L3, TGP_IN_R3, TGP_IN_HOME, TGP_IN_BACK,
	TGP_IN_L2 = 16, TGP_IN_R2 = 17,
	TGP_IN_LEFT_STICK = 18, TGP_IN_RIGHT_STICK = 19,
};
#define TGP_BUTTONS_MASK	0x0000FFFFu
#define TGP_INPUT_MASK_ALL	0x000FFFFFu

/* INPUT flags. */
#define TGP_INF_LEFT_SENSOR_FAULT	(1u << 0)
#define TGP_INF_RIGHT_SENSOR_FAULT	(1u << 1)
#define TGP_INF_FIRST			(1u << 2)	/* first frame since stream enable */

struct tgp_input {
	uint32_t timestamp_us;		/* MCU time the values were taken */
	uint32_t buttons;		/* bits 0..17 of TGP_IN_* */
	int16_t lx, ly, rx, ry;		/* -32767..32767, calibrated */
	uint16_t lt, rt;		/* 0..32767, calibrated */
	uint8_t flags;			/* TGP_INF_* */
} __attribute__((packed));

/* GET_RAW request: u8 flags. */
#define TGP_RAW_RESET_RANGE	(1u << 0)	/* restart min/max tracking after this read */

struct tgp_raw_sensor {
	uint8_t result;			/* 0 ok, 1 no ack, 2 not initialised */
	uint8_t status;			/* sensor status byte */
	uint16_t t, a, m, z;		/* big-endian words as read, converted to host order */
} __attribute__((packed));

struct tgp_raw_rsp {
	uint8_t status;
	uint32_t timestamp_us;
	struct tgp_raw_sensor sensor[2];
	int16_t stick[4];		/* lx ly rx ry before calibration (Q15) */
	uint16_t trigger[2];		/* lt rt, ADC in 12.4 fixed point */
	uint16_t buttons;		/* debounced, unmasked */
	int16_t stick_min[4];		/* since the last range reset */
	int16_t stick_max[4];
	uint16_t trigger_min[2];
	uint16_t trigger_max[2];
} __attribute__((packed));

/* Payload of the HEALTH event. */
struct tgp_health {
	uint32_t uptime_ms;
	uint32_t tx_frames;
	uint32_t rx_frames;
	uint16_t rx_crc_errors;
	uint16_t rx_line_errors;	/* framing, noise, overrun */
	uint16_t rx_dropped;		/* requests dropped, mailbox full */
	uint16_t tx_dropped;		/* input frames deferred, TX backlog */
	uint16_t i2c_errors[2];
	uint16_t sensor_reinits[2];
	uint8_t sensor_state[2];	/* 0 ok, 1 starting, 2 failed */
	uint16_t stick_rate;		/* sensor samples in the last second */
	uint16_t report_rate;		/* input frames in the last second */
	uint16_t adc_rate;		/* trigger conversions in the last second */
	uint16_t stack_free;		/* bytes never used */
	uint8_t flags;			/* TGP_HELLO_* */
} __attribute__((packed));

/* SET_BAUD: u32 baud. Response at the old rate; then both sides switch and
 * the host must send a valid frame within TGP_BAUD_COMMIT_MS or the MCU
 * returns to 115200. */
#define TGP_BAUD_DEFAULT	115200u
#define TGP_BAUD_COMMIT_MS	200u

/* Firmware image descriptor, at TGP_DESC_OFFSET from the image start. */
#define TGP_DESC_MAGIC		0x57464754u	/* "TGFW" */
#define TGP_DESC_OFFSET		0xD0u
#define TGP_DESC_VERSION_LEN	40

struct tgp_desc {
	uint32_t magic;
	uint16_t desc_version;		/* 1 */
	uint8_t proto_major;
	uint8_t proto_minor;
	uint32_t image_size;		/* bytes before the CRC-32 trailer */
	uint8_t fw_major;
	uint8_t fw_minor;
	uint8_t fw_patch;
	uint8_t reserved;
	char version[TGP_DESC_VERSION_LEN]; /* GET_VERSION text after "Vnn." */
} __attribute__((packed));

/* Legacy (stock) framing, only for the bootloader path. */
#define LEGACY_MAGIC		0x3D5AD3A5u
#define LEGACY_HDR_LEN		8
#define LEGACY_TYPE_CMD		1
#define LEGACY_CMD_NOP		0x01
#define LEGACY_CMD_GET_VERSION	0x02
#define LEGACY_CMD_GET_APP_SIZE	0x06
#define LEGACY_CMD_SET_TRANSMIT	0x09
#define LEGACY_CMD_UPGRADE	0xE9

#endif /* TGP_PROTO_H */
