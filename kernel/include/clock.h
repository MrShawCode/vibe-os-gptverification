#ifndef MYVIBEOS_CLOCK_H
#define MYVIBEOS_CLOCK_H

#include "types.h"

#define CLOCK_TICK_INTERVAL 1000000UL

void clock_init(void);
void clock_handle_interrupt(void);
void clock_print_status(void);
uint64_t clock_tick_count(void);

#endif