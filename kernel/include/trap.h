#ifndef MYVIBEOS_TRAP_H
#define MYVIBEOS_TRAP_H

#include "types.h"

struct trap_frame {
  uint64_t gpr[32];
  uint64_t sstatus;
  uint64_t sepc;
  uint64_t scause;
  uint64_t stval;
};

void trap_init(void);
void trap_dispatch(struct trap_frame *frame);
void trap_print_info(void);
void trap_print_last(void);
int trap_run_exception_test(void);
const struct trap_frame *trap_last_frame(void);

#endif