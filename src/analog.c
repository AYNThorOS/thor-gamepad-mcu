// SPDX-License-Identifier: BSD-3-Clause
#include "analog.h"
#include "board.h"
#include "config.h"
#include "cortex_m23.h"
#include "handlers.h"
#include "stickmath.h"
#include "system.h"

#define DMA_ADC (&DMA->CH[DMA_CH_ADC])

static volatile uint16_t adc_buf[2];
volatile uint16_t trigger_raw[2];
volatile uint32_t adc_scans;
static struct iir filt[2];
static volatile uint8_t filter_shift;

/* Bounded busy wait for bits to clear; the watchdog covers a hang anyway. */
static void wait_clear(volatile uint32_t *reg, uint32_t mask)
{
	uint32_t n = 200000;

	while ((*reg & mask) && n--)
		;
}

static void delay_loops(uint32_t n)
{
	while (n--)
		__asm volatile("nop");
}

void analog_set_filter(unsigned int shift)
{
	filter_shift = (uint8_t)shift;
}

/* (Re)starts the ADC; OVSAMPCTL may only change while ADCON = 0. */
void analog_init(const struct config *c)
{
	uint32_t os = (uint32_t)c->adc_oversample_log2;	/* 4..8 */
	uint32_t st = (uint32_t)c->adc_sample_time & 7;

	NVIC_DisableIRQ(DMA_Channel0_IRQn);
	RCU->AHBEN |= RCU_AHBEN_DMAEN | RCU_AHBEN_PAEN | RCU_AHBEN_PBEN;
	RCU->APB2RST |= RCU_APB2RST_ADCRST;
	RCU->APB2RST &= ~RCU_APB2RST_ADCRST;
	RCU->APB2EN |= RCU_APB2EN_ADCEN;

	GPIOA->PUD &= ~(3UL << (2 * ADC_CH_LT));
	GPIOA->CTL |= GPIO_MODE_ANALOG << (2 * ADC_CH_LT);	/* PA6 */
	GPIOB->PUD &= ~(3UL << 0);
	GPIOB->CTL |= GPIO_MODE_ANALOG << 0;			/* PB0 */

	/* Sum of 2^os conversions shifted to 16x the single-sample scale. */
	ADC->OVSAMPCTL = ADC_OVSAMPCTL_OVSR(os - 1) | ADC_OVSAMPCTL_OVSS(os - 4) |
			 ADC_OVSAMPCTL_OVSEN;
	ADC->SAMPT1 = (st << (3 * ADC_CH_LT)) | (st << (3 * ADC_CH_RT));
	ADC->RSQ0 = ADC_RSQ0_RL(2);
	ADC->RSQ2 = ADC_CH_LT | (ADC_CH_RT << 5);
	ADC->CTL0 = ADC_CTL0_SM;

	ADC->CTL1 = ADC_CTL1_ADCON;
	delay_loops(200);			/* > 14 ADC clocks of power-up */
	ADC->CTL1 |= ADC_CTL1_RSTCLB;
	wait_clear(&ADC->CTL1, ADC_CTL1_RSTCLB);
	ADC->CTL1 |= ADC_CTL1_CLB;
	wait_clear(&ADC->CTL1, ADC_CTL1_CLB);

	DMA_ADC->CTL = 0;
	DMA->INTC = DMA_FLAG_GIF(DMA_CH_ADC);
	DMA_ADC->PADDR = (uint32_t)&ADC->RDATA;
	DMA_ADC->MADDR = (uint32_t)adc_buf;
	DMA_ADC->CNT = 2;
	DMA_ADC->CTL = DMA_CTL_MNAGA | DMA_CTL_CMEN | DMA_CTL_PWIDTH_16 |
		       DMA_CTL_MWIDTH_16 | DMA_CTL_FTFIE | DMA_CTL_PRIO(1) |
		       DMA_CTL_CHEN;

	filt[0].primed = 0;
	filt[1].primed = 0;
	filter_shift = (uint8_t)c->trigger_filter_shift;
	NVIC_SetPriority(DMA_Channel0_IRQn, 2);
	NVIC_ClearPendingIRQ(DMA_Channel0_IRQn);
	NVIC_EnableIRQ(DMA_Channel0_IRQn);

	ADC->CTL1 = ADC_CTL1_ADCON | ADC_CTL1_CTN | ADC_CTL1_DMA |
		    ADC_CTL1_ETERC | ADC_CTL1_ETSRC_SW;
	ADC->CTL1 |= ADC_CTL1_SWRCST;
}

void DMA_Channel0_IRQHandler(void)
{
	unsigned int i;

	DMA->INTC = DMA_FLAG_GIF(DMA_CH_ADC);
	for (i = 0; i < 2; i++)
		trigger_raw[i] = (uint16_t)iir_update(&filt[i], adc_buf[i],
						       filter_shift);
	adc_scans++;
}
