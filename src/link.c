// SPDX-License-Identifier: BSD-3-Clause
#include "board.h"
#include "cortex_m23.h"
#include "handlers.h"
#include "link.h"
#include "system.h"
#include "tgp_proto.h"

#define RX_RING 256

static volatile uint8_t rx_ring[RX_RING];
static uint32_t rx_tail;

static uint8_t tx_ring[LINK_TX_RING];
static volatile uint32_t tx_head;	/* next byte to write */
static volatile uint32_t tx_tail;	/* first byte not yet sent */
static volatile uint32_t tx_used;
static volatile uint32_t tx_dma_len;	/* in flight, 0 = DMA idle */
static uint32_t cur_baud;

struct link_stats link_stats;
volatile uint8_t link_rx_activity;

#define DMA_TX (&DMA->CH[DMA_CH_USART1_TX])
#define DMA_RX (&DMA->CH[DMA_CH_USART1_RX])

static uint32_t baud_div(uint32_t baud)
{
	return (sysclk_hz + baud / 2) / baud;	/* 16x oversampling, 4-bit fraction */
}

int link_baud_ok(uint32_t baud)
{
	uint32_t div, actual, err;

	if (baud < 9600 || baud > sysclk_hz / 16)
		return 0;
	div = baud_div(baud);
	actual = sysclk_hz / div;
	err = actual > baud ? actual - baud : baud - actual;
	return err * 1000 <= baud * 15;
}

void link_set_baud(uint32_t baud)
{
	USART1->CTL0 &= ~USART_CTL0_UEN;
	USART1->BAUD = baud_div(baud);
	USART1->CTL0 |= USART_CTL0_UEN;
	cur_baud = baud;
}

uint32_t link_baud(void)
{
	return cur_baud;
}

static void gpio_af(GPIO_TypeDef *g, unsigned int pin, unsigned int af,
		    unsigned int pud)
{
	volatile uint32_t *afsel = pin < 8 ? &g->AFSEL0 : &g->AFSEL1;
	unsigned int s = (pin & 7) * 4;

	*afsel = (*afsel & ~(0xFUL << s)) | ((uint32_t)af << s);
	g->OSPD = (g->OSPD & ~(3UL << (2 * pin))) | (GPIO_OSPD_50MHZ << (2 * pin));
	g->PUD = (g->PUD & ~(3UL << (2 * pin))) | ((uint32_t)pud << (2 * pin));
	g->OMODE &= ~(1UL << pin);
	g->CTL = (g->CTL & ~(3UL << (2 * pin))) | (GPIO_MODE_AF << (2 * pin));
}

void link_init(void)
{
	RCU->AHBEN |= RCU_AHBEN_DMAEN | RCU_AHBEN_PAEN;
	RCU->APB1RST |= RCU_APB1RST_USART1RST;	/* whatever the bootloader left */
	RCU->APB1RST &= ~RCU_APB1RST_USART1RST;
	RCU->APB1EN |= RCU_APB1EN_USART1EN;

	gpio_af(GPIOA, LINK_TX_PIN, LINK_AF, GPIO_PUD_PULLUP);
	gpio_af(GPIOA, LINK_RX_PIN, LINK_AF, GPIO_PUD_PULLUP);

	/* RX: circular DMA; the idle-line and half/full interrupts drain it. */
	DMA_RX->CTL = 0;
	DMA_RX->PADDR = (uint32_t)&USART1->RDATA;
	DMA_RX->MADDR = (uint32_t)rx_ring;
	DMA_RX->CNT = RX_RING;
	DMA_RX->CTL = DMA_CTL_MNAGA | DMA_CTL_CMEN | DMA_CTL_HTFIE |
		      DMA_CTL_FTFIE | DMA_CTL_PRIO(3) | DMA_CTL_CHEN;

	DMA_TX->CTL = 0;
	DMA_TX->PADDR = (uint32_t)&USART1->TDATA;

	USART1->CTL0 = 0;
	USART1->CTL1 = 0;			/* 1 stop bit */
	USART1->CTL2 = USART_CTL2_DENR | USART_CTL2_DENT | USART_CTL2_ERRIE;
	USART1->BAUD = baud_div(TGP_BAUD_DEFAULT);
	cur_baud = TGP_BAUD_DEFAULT;
	USART1->CTL0 = USART_CTL0_IDLEIE | USART_CTL0_REN | USART_CTL0_TEN |
		       USART_CTL0_UEN;

	/* Same priority: the two handlers never preempt each other, so the
	 * receive path needs no locking. */
	NVIC_SetPriority(USART1_IRQn, 1);
	NVIC_SetPriority(DMA_Channel3_4_IRQn, 1);
	NVIC_ClearPendingIRQ(USART1_IRQn);
	NVIC_ClearPendingIRQ(DMA_Channel3_4_IRQn);
	NVIC_EnableIRQ(USART1_IRQn);
	NVIC_EnableIRQ(DMA_Channel3_4_IRQn);
}

static void rx_poll(void)
{
	uint32_t head = RX_RING - DMA_RX->CNT;

	if (head >= RX_RING)
		head = 0;
	if (rx_tail != head)
		link_rx_activity = 1;
	while (rx_tail != head) {
		link_rx_byte(rx_ring[rx_tail]);
		rx_tail = (rx_tail + 1) % RX_RING;
	}
}

/* Called with interrupts masked or from the DMA interrupt. */
static void tx_kick(void)
{
	uint32_t len;

	if (tx_dma_len || !tx_used)
		return;
	len = LINK_TX_RING - tx_tail;
	if (len > tx_used)
		len = tx_used;
	DMA_TX->CTL = 0;
	/* TC is set again after the last byte of this transfer. */
	USART1->INTC = USART_INTC_TCC;
	DMA_TX->MADDR = (uint32_t)&tx_ring[tx_tail];
	DMA_TX->CNT = len;
	tx_dma_len = len;
	DMA_TX->CTL = DMA_CTL_DIR_M2P | DMA_CTL_MNAGA | DMA_CTL_FTFIE |
		      DMA_CTL_PRIO(2) | DMA_CTL_CHEN;
}

int link_send(const uint8_t *buf, size_t len, size_t reserve)
{
	uint32_t primask = __get_PRIMASK();
	size_t i;
	int ok = 0;

	__disable_irq();
	if (tx_used + len + reserve <= LINK_TX_RING) {
		for (i = 0; i < len; i++) {
			tx_ring[tx_head] = buf[i];
			tx_head = (tx_head + 1) % LINK_TX_RING;
		}
		tx_used += len;
		link_stats.tx_frames++;
		tx_kick();
		ok = 1;
	}
	__set_PRIMASK(primask);
	return ok;
}

size_t link_tx_backlog(void)
{
	return tx_used;
}

int link_tx_idle(void)
{
	return !tx_used && !tx_dma_len && (USART1->STAT & USART_STAT_TC);
}

void USART1_IRQHandler(void)
{
	uint32_t stat = USART1->STAT;
	uint32_t err = stat & (USART_STAT_PERR | USART_STAT_FERR |
			       USART_STAT_NERR | USART_STAT_ORERR);

	if (err) {
		USART1->INTC = err;	/* same bit positions in INTC */
		link_stats.line_errors++;
		link_rx_activity = 1;
	}
	if (stat & USART_STAT_IDLEF)
		USART1->INTC = USART_INTC_IDLEC;
	rx_poll();
}

void DMA_Channel3_4_IRQHandler(void)
{
	uint32_t f = DMA->INTF;

	if (f & (DMA_FLAG_HTF(DMA_CH_USART1_RX) | DMA_FLAG_FTF(DMA_CH_USART1_RX))) {
		DMA->INTC = DMA_FLAG_GIF(DMA_CH_USART1_RX);
		rx_poll();
	}
	if (f & DMA_FLAG_FTF(DMA_CH_USART1_TX)) {
		DMA->INTC = DMA_FLAG_GIF(DMA_CH_USART1_TX);
		DMA_TX->CTL = 0;
		tx_tail = (tx_tail + tx_dma_len) % LINK_TX_RING;
		tx_used -= tx_dma_len;
		tx_dma_len = 0;
		tx_kick();
	}
}
