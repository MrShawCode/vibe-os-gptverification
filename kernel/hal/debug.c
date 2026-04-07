#include "debug.h"
#include "log.h"
#include "panic.h"
#include "trap.h"

void debug_dump_trap_frame(const struct trap_frame *frame) {
  if (frame == 0) {
    log_printf("debug dump: trap frame is null\n");
    return;
  }

  log_printf("trap frame dump:\n");
  log_printf("  sstatus=0x%lx sepc=0x%lx scause=0x%lx stval=0x%lx\n",
             frame->sstatus, frame->sepc, frame->scause, frame->stval);
  log_printf("  ra=0x%lx sp=0x%lx gp=0x%lx tp=0x%lx\n",
             frame->gpr[1], frame->gpr[2], frame->gpr[3], frame->gpr[4]);
  log_printf("  a0=0x%lx a1=0x%lx a2=0x%lx a3=0x%lx\n",
             frame->gpr[10], frame->gpr[11], frame->gpr[12], frame->gpr[13]);
  log_printf("  a4=0x%lx a5=0x%lx a6=0x%lx a7=0x%lx\n",
             frame->gpr[14], frame->gpr[15], frame->gpr[16], frame->gpr[17]);
}

void debug_assert_fail(const char *expr, const char *file, unsigned long line) {
  panic("assertion failed: %s at %s:%lu", expr, file, line);
}