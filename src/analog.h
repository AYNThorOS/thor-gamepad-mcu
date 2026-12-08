/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Triggers: the ADC scans PA6/PB0 continuously with hardware oversampling,
 * DMA writes each result pair to RAM, and the DMA interrupt applies the
 * optional IIR filter. Values are 12-bit ADC counts in 12.4 fixed point
 * whatever the oversampling ratio.
 */
#ifndef ANALOG_H
#define ANALOG_H

#include <stdint.h>

struct config;

extern volatile uint16_t trigger_raw[2];	/* filtered, 12.4 */
extern volatile uint32_t adc_scans;

void analog_init(const struct config *c);
void analog_set_filter(unsigned int shift);

#endif /* ANALOG_H */
