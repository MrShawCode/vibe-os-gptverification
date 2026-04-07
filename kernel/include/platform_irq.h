#ifndef MYVIBEOS_PLATFORM_IRQ_H
#define MYVIBEOS_PLATFORM_IRQ_H

#include "types.h"

#define PLATFORM_IRQ_NONE ((uint32_t)-1)

void platform_irq_init(void);
int platform_irq_enable(unsigned irq);
int platform_irq_disable(unsigned irq);
uint32_t platform_irq_claim(void);
void platform_irq_complete(uint32_t irq);
void platform_irq_print_summary(void);

#endif