/* SPDX-License-Identifier: BSD-3-Clause */
/* Exception and interrupt handlers in the vector table (startup.c). */
#ifndef HANDLERS_H
#define HANDLERS_H

void Reset_Handler(void);
void NMI_Handler(void);
void HardFault_Handler(void);
void SysTick_Handler(void);
void DMA_Channel0_IRQHandler(void);
void DMA_Channel3_4_IRQHandler(void);
void TIMER5_IRQHandler(void);
void USART1_IRQHandler(void);

#endif /* HANDLERS_H */
