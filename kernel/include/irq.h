#ifndef MYVIBEOS_IRQ_H
#define MYVIBEOS_IRQ_H

#include "types.h"

#define IRQ_MAX_SOURCES 16

typedef void (*irq_handler_t)(unsigned irq, void *ctx);

void irq_init(void);
int irq_register(unsigned irq, const char *name, irq_handler_t handler, void *ctx);
int irq_enable(unsigned irq);
int irq_disable(unsigned irq);
void irq_enable_cpu(void);
void irq_handle_external_interrupt(void);
void irq_print_status(void);

#endif