/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Minimal GD32E23x register definitions: only the peripherals and bits this
 * firmware uses. Written from the GD32E23x User Manual (Rev 1.0) and the
 * GD32E230xx Datasheet (Rev 3.1); section numbers refer to the user manual.
 * Names follow the manual so they can be checked against it.
 */
#ifndef GD32E23X_REGS_H
#define GD32E23X_REGS_H

#include <stdint.h>

#define __IO volatile
#define BIT(n) (1UL << (n))

/* 1.3 Memory map */
#define FLASH_BASE      0x08000000UL
#define SRAM_BASE       0x20000000UL
#define APB1_BASE       0x40000000UL
#define APB2_BASE       0x40010000UL
#define AHB1_BASE       0x40020000UL
#define AHB2_BASE       0x48000000UL

/* 1.6 Device electronic signature */
#define DEVSIG_DENSITY  (*(const __IO uint32_t *)0x1FFFF7E0UL)
#define DEVSIG_UID_BASE 0x1FFFF7ACUL

/* 4.3 RCU */
typedef struct {
	__IO uint32_t CTL0;	/* 0x00 */
	__IO uint32_t CFG0;	/* 0x04 */
	__IO uint32_t INT;	/* 0x08 */
	__IO uint32_t APB2RST;	/* 0x0C */
	__IO uint32_t APB1RST;	/* 0x10 */
	__IO uint32_t AHBEN;	/* 0x14 */
	__IO uint32_t APB2EN;	/* 0x18 */
	__IO uint32_t APB1EN;	/* 0x1C */
	__IO uint32_t BDCTL;	/* 0x20 */
	__IO uint32_t RSTSCK;	/* 0x24 */
	__IO uint32_t AHBRST;	/* 0x28 */
	__IO uint32_t CFG1;	/* 0x2C */
	__IO uint32_t CFG2;	/* 0x30 */
	__IO uint32_t CTL1;	/* 0x34 */
} RCU_TypeDef;
#define RCU ((RCU_TypeDef *)(AHB1_BASE + 0x1000))

#define RCU_CTL0_IRC8MEN	BIT(0)
#define RCU_CTL0_IRC8MSTB	BIT(1)
#define RCU_CTL0_HXTALEN	BIT(16)
#define RCU_CTL0_HXTALSTB	BIT(17)
#define RCU_CTL0_HXTALBPS	BIT(18)
#define RCU_CTL0_CKMEN		BIT(19)
#define RCU_CTL0_PLLEN		BIT(24)
#define RCU_CTL0_PLLSTB		BIT(25)

#define RCU_CFG0_SCS_MASK	(3UL << 0)
#define RCU_CFG0_SCS_IRC8M	(0UL << 0)
#define RCU_CFG0_SCS_PLL	(2UL << 0)
#define RCU_CFG0_SCSS_MASK	(3UL << 2)
#define RCU_CFG0_SCSS_IRC8M	(0UL << 2)
#define RCU_CFG0_SCSS_PLL	(2UL << 2)
#define RCU_CFG0_AHBPSC_MASK	(0xFUL << 4)
#define RCU_CFG0_APB1PSC_MASK	(7UL << 8)
#define RCU_CFG0_APB2PSC_MASK	(7UL << 11)
#define RCU_CFG0_ADCPSC_MASK	(3UL << 14)
#define RCU_CFG0_ADCPSC_APB2_DIV6 (2UL << 14)	/* with CFG2.ADCPSC[2] = 0 */
#define RCU_CFG0_PLLSEL		BIT(16)		/* 1: HXTAL, 0: IRC8M/2 */
#define RCU_CFG0_PLLPREDV	BIT(17)
#define RCU_CFG0_PLLMF_LO_MASK	(0xFUL << 18)
#define RCU_CFG0_PLLMF_HI	BIT(27)
/* PLLMF code n (0..31) multiplies by n + 2, except code 15 which is x16 too. */
#define RCU_CFG0_PLLMF(code)	((((uint32_t)(code) & 0xFUL) << 18) | \
				 ((((uint32_t)(code) >> 4) & 1UL) << 27))

#define RCU_INT_CKMIC		BIT(23)
#define RCU_INT_CKMIF		BIT(7)

#define RCU_AHBEN_DMAEN		BIT(0)
#define RCU_AHBEN_SRAMSPEN	BIT(2)
#define RCU_AHBEN_FMCSPEN	BIT(4)
#define RCU_AHBEN_CRCEN		BIT(6)
#define RCU_AHBEN_PAEN		BIT(17)
#define RCU_AHBEN_PBEN		BIT(18)

#define RCU_APB2EN_ADCEN	BIT(9)
#define RCU_APB2RST_ADCRST	BIT(9)

#define RCU_APB1EN_TIMER5EN	BIT(4)
#define RCU_APB1EN_USART1EN	BIT(17)
#define RCU_APB1RST_TIMER5RST	BIT(4)
#define RCU_APB1RST_USART1RST	BIT(17)

#define RCU_RSTSCK_RSTFC	BIT(24)
#define RCU_RSTSCK_OBLRSTF	BIT(25)
#define RCU_RSTSCK_EPRSTF	BIT(26)
#define RCU_RSTSCK_PORRSTF	BIT(27)
#define RCU_RSTSCK_SWRSTF	BIT(28)
#define RCU_RSTSCK_FWDGTRSTF	BIT(29)
#define RCU_RSTSCK_WWDGTRSTF	BIT(30)
#define RCU_RSTSCK_LPRSTF	BIT(31)

#define RCU_CFG2_ADCSEL		BIT(8)		/* 1: APB2/AHB divided clock */
#define RCU_CFG2_ADCPSC2	BIT(31)

/* 2.4 FMC */
typedef struct {
	__IO uint32_t WS;	/* 0x00 */
	__IO uint32_t KEY;	/* 0x04 */
	__IO uint32_t OBKEY;	/* 0x08 */
	__IO uint32_t STAT;	/* 0x0C */
	__IO uint32_t CTL;	/* 0x10 */
	__IO uint32_t ADDR;	/* 0x14 */
} FMC_TypeDef;
#define FMC ((FMC_TypeDef *)(AHB1_BASE + 0x2000))

#define FMC_WS_WSCNT_MASK	(7UL << 0)
#define FMC_WS_WSCNT_2		(2UL << 0)	/* <= 72 MHz */
#define FMC_WS_PFEN		BIT(4)
#define FMC_KEY1		0x45670123UL
#define FMC_KEY2		0xCDEF89ABUL
#define FMC_STAT_BUSY		BIT(0)
#define FMC_STAT_PGERR		BIT(2)
#define FMC_STAT_WPERR		BIT(4)
#define FMC_STAT_ENDF		BIT(5)
#define FMC_CTL_PER		BIT(1)
#define FMC_CTL_START		BIT(6)
#define FMC_CTL_LK		BIT(7)
#define FMC_PAGE_SIZE		1024UL

/* 6.4 GPIO */
typedef struct {
	__IO uint32_t CTL;	/* 0x00: 2 bits per pin, 0 in, 1 out, 2 AF, 3 analog */
	__IO uint32_t OMODE;	/* 0x04: 1 = open drain */
	__IO uint32_t OSPD;	/* 0x08 */
	__IO uint32_t PUD;	/* 0x0C: 1 pull-up, 2 pull-down */
	__IO uint32_t ISTAT;	/* 0x10 */
	__IO uint32_t OCTL;	/* 0x14 */
	__IO uint32_t BOP;	/* 0x18: [15:0] set, [31:16] clear */
	__IO uint32_t LOCK;	/* 0x1C */
	__IO uint32_t AFSEL0;	/* 0x20 */
	__IO uint32_t AFSEL1;	/* 0x24 */
	__IO uint32_t BC;	/* 0x28 */
	__IO uint32_t TG;	/* 0x2C */
} GPIO_TypeDef;
#define GPIOA ((GPIO_TypeDef *)(AHB2_BASE + 0x0000))
#define GPIOB ((GPIO_TypeDef *)(AHB2_BASE + 0x0400))

#define GPIO_MODE_INPUT		0UL
#define GPIO_MODE_OUTPUT	1UL
#define GPIO_MODE_AF		2UL
#define GPIO_MODE_ANALOG	3UL
#define GPIO_PUD_NONE		0UL
#define GPIO_PUD_PULLUP		1UL
#define GPIO_PUD_PULLDOWN	2UL
#define GPIO_OSPD_2MHZ		0UL
#define GPIO_OSPD_10MHZ		1UL
#define GPIO_OSPD_50MHZ		3UL

/* 7.4 CRC */
typedef struct {
	__IO uint32_t DATA;	/* 0x00 */
	__IO uint32_t FDATA;	/* 0x04 */
	__IO uint32_t CTL;	/* 0x08 */
	uint32_t RESERVED0;
	__IO uint32_t IDATA;	/* 0x10 */
	__IO uint32_t POLY;	/* 0x14 */
} CRC_TypeDef;
#define CRCU ((CRC_TypeDef *)(AHB1_BASE + 0x3000))

#define CRC_CTL_RST		BIT(0)
#define CRC_CTL_PS_32		(0UL << 3)
#define CRC_CTL_REV_I_WORD	(3UL << 5)
#define CRC_CTL_REV_O		BIT(7)

/* 8.5 DMA */
typedef struct {
	__IO uint32_t CTL;	/* 0x08 + 0x14 * x */
	__IO uint32_t CNT;
	__IO uint32_t PADDR;
	__IO uint32_t MADDR;
	uint32_t RESERVED;
} DMA_Channel_TypeDef;

typedef struct {
	__IO uint32_t INTF;	/* 0x00 */
	__IO uint32_t INTC;	/* 0x04 */
	DMA_Channel_TypeDef CH[5];
} DMA_TypeDef;
#define DMA ((DMA_TypeDef *)(AHB1_BASE + 0x0000))

#define DMA_CTL_CHEN		BIT(0)
#define DMA_CTL_FTFIE		BIT(1)
#define DMA_CTL_HTFIE		BIT(2)
#define DMA_CTL_ERRIE		BIT(3)
#define DMA_CTL_DIR_M2P		BIT(4)
#define DMA_CTL_CMEN		BIT(5)
#define DMA_CTL_PNAGA		BIT(6)
#define DMA_CTL_MNAGA		BIT(7)
#define DMA_CTL_PWIDTH_16	(1UL << 8)
#define DMA_CTL_PWIDTH_32	(2UL << 8)
#define DMA_CTL_MWIDTH_16	(1UL << 10)
#define DMA_CTL_PRIO(n)		((uint32_t)(n) << 12)

#define DMA_FLAG_GIF(ch)	BIT(4 * (ch) + 0)
#define DMA_FLAG_FTF(ch)	BIT(4 * (ch) + 1)
#define DMA_FLAG_HTF(ch)	BIT(4 * (ch) + 2)
#define DMA_FLAG_ERR(ch)	BIT(4 * (ch) + 3)

/* Table 8-3, default (not remapped) request mapping. */
#define DMA_CH_ADC		0
#define DMA_CH_USART1_TX	3
#define DMA_CH_USART1_RX	4

/* 10.5 ADC */
typedef struct {
	__IO uint32_t STAT;	/* 0x00 */
	__IO uint32_t CTL0;	/* 0x04 */
	__IO uint32_t CTL1;	/* 0x08 */
	__IO uint32_t SAMPT0;	/* 0x0C */
	__IO uint32_t SAMPT1;	/* 0x10 */
	__IO uint32_t IOFF[4];	/* 0x14 */
	__IO uint32_t WDHT;	/* 0x24 */
	__IO uint32_t WDLT;	/* 0x28 */
	__IO uint32_t RSQ0;	/* 0x2C */
	__IO uint32_t RSQ1;	/* 0x30 */
	__IO uint32_t RSQ2;	/* 0x34 */
	__IO uint32_t ISQ;	/* 0x38 */
	__IO uint32_t IDATA[4];	/* 0x3C */
	__IO uint32_t RDATA;	/* 0x4C */
	uint32_t RESERVED[12];	/* 0x50 - 0x7C */
	__IO uint32_t OVSAMPCTL; /* 0x80 */
} ADC_TypeDef;
#define ADC ((ADC_TypeDef *)(APB2_BASE + 0x2400))

#define ADC_CTL0_SM		BIT(8)
#define ADC_CTL1_ADCON		BIT(0)
#define ADC_CTL1_CTN		BIT(1)
#define ADC_CTL1_CLB		BIT(2)
#define ADC_CTL1_RSTCLB		BIT(3)
#define ADC_CTL1_DMA		BIT(8)
#define ADC_CTL1_ETSRC_SW	(7UL << 17)
#define ADC_CTL1_ETERC		BIT(20)
#define ADC_CTL1_SWRCST		BIT(22)
#define ADC_RSQ0_RL(n)		((uint32_t)((n) - 1) << 20)
#define ADC_OVSAMPCTL_OVSEN	BIT(0)
#define ADC_OVSAMPCTL_OVSR(n)	((uint32_t)(n) << 2)	/* ratio 2^(n+1) */
#define ADC_OVSAMPCTL_OVSS(n)	((uint32_t)(n) << 5)	/* right shift */

/* 12.1 FWDGT */
typedef struct {
	__IO uint32_t CTL;	/* 0x00 */
	__IO uint32_t PSC;	/* 0x04 */
	__IO uint32_t RLD;	/* 0x08 */
	__IO uint32_t STAT;	/* 0x0C */
	__IO uint32_t WND;	/* 0x10 */
} FWDGT_TypeDef;
#define FWDGT ((FWDGT_TypeDef *)(APB1_BASE + 0x3000))
#define FWDGT_KEY_ENABLE	0xCCCCUL
#define FWDGT_KEY_RELOAD	0xAAAAUL
#define FWDGT_KEY_UNLOCK	0x5555UL
#define FWDGT_STAT_PUD		BIT(0)
#define FWDGT_STAT_RUD		BIT(1)

/* 14.6 Basic timer TIMER5 */
typedef struct {
	__IO uint32_t CTL0;	/* 0x00 */
	__IO uint32_t CTL1;	/* 0x04 */
	uint32_t RESERVED0;
	__IO uint32_t DMAINTEN;	/* 0x0C */
	__IO uint32_t INTF;	/* 0x10 */
	__IO uint32_t SWEVG;	/* 0x14 */
	uint32_t RESERVED1[3];
	__IO uint32_t CNT;	/* 0x24 */
	__IO uint32_t PSC;	/* 0x28 */
	__IO uint32_t CAR;	/* 0x2C */
} TIMER_Basic_TypeDef;
#define TIMER5 ((TIMER_Basic_TypeDef *)(APB1_BASE + 0x1000))
#define TIMER_CTL0_CEN		BIT(0)
#define TIMER_CTL0_ARSE		BIT(7)
#define TIMER_DMAINTEN_UPIE	BIT(0)
#define TIMER_INTF_UPIF		BIT(0)
#define TIMER_SWEVG_UPG		BIT(0)

/* 16.4 USART */
typedef struct {
	__IO uint32_t CTL0;	/* 0x00 */
	__IO uint32_t CTL1;	/* 0x04 */
	__IO uint32_t CTL2;	/* 0x08 */
	__IO uint32_t BAUD;	/* 0x0C */
	__IO uint32_t GP;	/* 0x10 */
	__IO uint32_t RT;	/* 0x14 (reserved in USART1) */
	__IO uint32_t CMD;	/* 0x18 */
	__IO uint32_t STAT;	/* 0x1C */
	__IO uint32_t INTC;	/* 0x20 */
	__IO uint32_t RDATA;	/* 0x24 */
	__IO uint32_t TDATA;	/* 0x28 */
} USART_TypeDef;
#define USART1 ((USART_TypeDef *)(APB1_BASE + 0x4400))

#define USART_CTL0_UEN		BIT(0)
#define USART_CTL0_REN		BIT(2)
#define USART_CTL0_TEN		BIT(3)
#define USART_CTL0_IDLEIE	BIT(4)
#define USART_CTL2_ERRIE	BIT(0)
#define USART_CTL2_DENR		BIT(6)
#define USART_CTL2_DENT		BIT(7)
#define USART_STAT_PERR		BIT(0)
#define USART_STAT_FERR		BIT(1)
#define USART_STAT_NERR		BIT(2)
#define USART_STAT_ORERR	BIT(3)
#define USART_STAT_IDLEF	BIT(4)
#define USART_STAT_TC		BIT(6)
#define USART_STAT_TBE		BIT(7)
#define USART_STAT_BSY		BIT(16)
#define USART_INTC_PEC		BIT(0)
#define USART_INTC_FEC		BIT(1)
#define USART_INTC_NEC		BIT(2)
#define USART_INTC_OREC		BIT(3)
#define USART_INTC_IDLEC	BIT(4)
#define USART_INTC_TCC		BIT(6)

/* 5.2 Interrupt numbers (Table 5-2) */
enum irqn {
	NonMaskableInt_IRQn = -14,
	HardFault_IRQn = -13,
	SVCall_IRQn = -5,
	PendSV_IRQn = -2,
	SysTick_IRQn = -1,
	WWDGT_IRQn = 0,
	LVD_IRQn = 1,
	RTC_IRQn = 2,
	FMC_IRQn = 3,
	RCU_IRQn = 4,
	EXTI0_1_IRQn = 5,
	EXTI2_3_IRQn = 6,
	EXTI4_15_IRQn = 7,
	DMA_Channel0_IRQn = 9,
	DMA_Channel1_2_IRQn = 10,
	DMA_Channel3_4_IRQn = 11,
	ADC_CMP_IRQn = 12,
	TIMER0_BRK_UP_TRG_COM_IRQn = 13,
	TIMER0_Channel_IRQn = 14,
	TIMER2_IRQn = 16,
	TIMER5_IRQn = 17,
	TIMER13_IRQn = 19,
	TIMER14_IRQn = 20,
	TIMER15_IRQn = 21,
	TIMER16_IRQn = 22,
	I2C0_EV_IRQn = 23,
	I2C1_EV_IRQn = 24,
	SPI0_IRQn = 25,
	SPI1_IRQn = 26,
	USART0_IRQn = 27,
	USART1_IRQn = 28,
	I2C0_ER_IRQn = 32,
	I2C1_ER_IRQn = 34,
};
#define NUM_IRQS 35

#endif /* GD32E23X_REGS_H */
