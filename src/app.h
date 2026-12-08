/* SPDX-License-Identifier: BSD-3-Clause */
/* Application state shared between the main loop and the protocol layer. */
#ifndef APP_H
#define APP_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "tgp_proto.h"

struct app_state {
	uint8_t safe_mode;		/* sensors and ADC not started */
	uint16_t stick_rate;		/* per second, last second */
	uint16_t report_rate;
	uint16_t adc_rate;
	volatile uint32_t pending;	/* CFG_CHANGED_* not yet applied */
};

extern struct config cfg;
extern struct app_state app;

/* Image descriptor (startup.c). */
extern const struct tgp_desc fw_desc;

/* cmd.c */
extern volatile uint8_t host_seen;	/* a valid frame arrived since reset */
void cmd_init(void);
void cmd_poll(void);
/* Sends an unsolicited frame; returns 0 if not sent (TX full or a baud
 * rate change in progress). */
int event_send(uint8_t type, const void *payload, size_t len);
void health_fill(struct tgp_health *h);
uint8_t hello_flags(void);

#endif /* APP_H */
