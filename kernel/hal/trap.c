#include "clock.h"
#include "debug.h"
#include "irq.h"
#include "log.h"
#include "panic.h"
#include "proc.h"
#include "trap.h"
#include "csr.h"

extern void trap_entry(void);

#define SCAUSE_INTERRUPT_BIT (1UL << 63)
#define SCAUSE_CODE_MASK (~SCAUSE_INTERRUPT_BIT)
#define SCAUSE_USER_ECALL 8UL
#define SCAUSE_ILLEGAL_INSTRUCTION 2UL
#define SCAUSE_SUPERVISOR_TIMER 5UL
#define SCAUSE_SUPERVISOR_EXTERNAL 9UL

static struct trap_frame g_last_trap;
static int g_have_last_trap;
static int g_exception_test_armed;

static void trap_copy_frame(struct trap_frame *dst, const struct trap_frame *src) {
  size_t i;

  for (i = 0; i < 32; ++i) {
    dst->gpr[i] = src->gpr[i];
  }
  dst->sstatus = src->sstatus;
  dst->sepc = src->sepc;
  dst->scause = src->scause;
  dst->stval = src->stval;
}

static const char *trap_exception_name(uint64_t code) {
  switch (code) {
    case 2:
      return "illegal instruction";
    case 3:
      return "breakpoint";
    case 8:
      return "environment call from U-mode";
    case 9:
      return "environment call from S-mode";
    case 12:
      return "instruction page fault";
    case 13:
      return "load page fault";
    case 15:
      return "store page fault";
    default:
      return "other synchronous exception";
  }
}

static const char *trap_interrupt_name(uint64_t code) {
  switch (code) {
    case SCAUSE_SUPERVISOR_TIMER:
      return "supervisor timer interrupt";
    case SCAUSE_SUPERVISOR_EXTERNAL:
      return "supervisor external interrupt";
    default:
      return "other supervisor interrupt";
  }
}

void trap_init(void) {
  csr_write_sscratch(0);
  csr_write_stvec((uint64_t)trap_entry);
  log_printf("trap init: stvec=0x%lx mode=direct\n", csr_read_stvec() & ~0x3UL);
}

void trap_dispatch(struct trap_frame *frame) {
  uint64_t scause = frame->scause;
  uint64_t code = scause & SCAUSE_CODE_MASK;
  int is_interrupt = (scause & SCAUSE_INTERRUPT_BIT) != 0;

  trap_copy_frame(&g_last_trap, frame);
  g_have_last_trap = 1;

  if (is_interrupt) {
    if (code == SCAUSE_SUPERVISOR_TIMER) {
      clock_handle_interrupt();
      (void)proc_handle_timer_interrupt(frame);
      return;
    }
    if (code == SCAUSE_SUPERVISOR_EXTERNAL) {
      irq_handle_external_interrupt();
      return;
    }

    log_printf("trap interrupt: %s (code=%lu)\n", trap_interrupt_name(code), code);
    debug_dump_trap_frame(frame);
    return;
  }

  if (code == SCAUSE_USER_ECALL && proc_handle_user_trap(frame)) {
    return;
  }

  log_printf("trap exception: %s (code=%lu)\n", trap_exception_name(code), code);
  log_printf("  sepc=0x%lx stval=0x%lx sstatus=0x%lx scause=0x%lx\n",
             frame->sepc, frame->stval, frame->sstatus, frame->scause);

  if (g_exception_test_armed && code == SCAUSE_ILLEGAL_INSTRUCTION) {
    g_exception_test_armed = 0;
    frame->sepc += 4;
    return;
  }

  debug_dump_trap_frame(frame);
  panic("unhandled synchronous exception: %s", trap_exception_name(code));
}

void trap_print_info(void) {
  uint64_t stvec = csr_read_stvec();

  log_printf("trap configuration:\n");
  log_printf("  stvec base=0x%lx mode=%s\n", stvec & ~0x3UL,
             (stvec & 0x3UL) == 0 ? "direct" : "non-direct");
  log_printf("  trap frame size=%lu bytes\n", (uint64_t)sizeof(struct trap_frame));
  log_printf("  saved CSRs: sstatus sepc scause stval\n");
  log_printf("supported synchronous exceptions:\n");
  log_printf("  illegal instruction, breakpoint, env call, page faults\n");
  log_printf("supported interrupt classes:\n");
  log_printf("  supervisor timer interrupt -> clock layer -> scheduler preemption hook\n");
  log_printf("  supervisor external interrupt -> generic IRQ layer -> platform external controller\n");
  log_printf("current stage boundary:\n");
  log_printf("  OpenSBI handles M-mode and timer firmware call interface only\n");
  log_printf("  MyVibeOS S-mode owns trap entry, timer tick path, and external IRQ control path\n");
}

void trap_print_last(void) {
  if (!g_have_last_trap) {
    log_printf("trap last: no trap recorded yet\n");
    return;
  }

  log_printf("last trap snapshot:\n");
  log_printf("  scause=0x%lx\n", g_last_trap.scause);
  log_printf("  sepc=0x%lx\n", g_last_trap.sepc);
  log_printf("  stval=0x%lx\n", g_last_trap.stval);
  log_printf("  sstatus=0x%lx\n", g_last_trap.sstatus);
  debug_dump_trap_frame(&g_last_trap);
}

int trap_run_exception_test(void) {
  g_have_last_trap = 0;
  g_exception_test_armed = 1;
  __asm__ volatile(".word 0" ::: "memory");
  return g_have_last_trap;
}

const struct trap_frame *trap_last_frame(void) {
  return g_have_last_trap ? &g_last_trap : 0;
}
