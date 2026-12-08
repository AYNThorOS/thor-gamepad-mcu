/* SPDX-License-Identifier: BSD-3-Clause */
/* Host link: USART1 with circular DMA reception and ring-buffered DMA
 * transmission. */
#ifndef LINK_H
#define LINK_H

#include <stddef.h>
#include <stdint.h>

#include "tgp_proto.h"

#define LINK_TX_RING		512
/* Space kept free for responses: input frames never take the last bytes. */
#define LINK_TX_RESERVE		(TGP_MAX_FRAME + 16)

struct link_stats {
	uint32_t tx_frames;
	uint16_t line_errors;
};

extern struct link_stats link_stats;
/* Set once anything (bytes or line errors) arrived since reset. */
extern volatile uint8_t link_rx_activity;

void link_init(void);
/* Queues a whole frame; returns 0 if it does not fit (keeping reserve
 * bytes free). Callable from thread and interrupt context. */
int link_send(const uint8_t *buf, size_t len, size_t reserve);
/* Nothing queued and the shift register is empty. */
int link_tx_idle(void);
/* Bytes queued and not yet handed to the DMA or sent. */
size_t link_tx_backlog(void);
/* Returns 0 if the rate is not reachable within 1.5 %. */
int link_baud_ok(uint32_t baud);
void link_set_baud(uint32_t baud);
uint32_t link_baud(void);

/* Implemented by the protocol layer; called from the link interrupts with
 * each received byte. */
void link_rx_byte(uint8_t b);

#endif /* LINK_H */
