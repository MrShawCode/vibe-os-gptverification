#include "clock.h"
#include "csr.h"
#include "error.h"
#include "log.h"
#include "sbi.h"

static uint64_t g_ticks;
static uint64_t g_last_interrupt_time;
static uint64_t g_next_deadline;
static uint64_t g_last_program_result;
static int g_initialized;

static void clock_program_next(uint64_t base_time) {
  long rc;

  g_next_deadline = base_time + CLOCK_TICK_INTERVAL;
  rc = sbi_set_timer(g_next_deadline);
  g_last_program_result = (uint64_t)rc;
  if (rc != SBI_SUCCESS) {
    error_log("sbi_set_timer", MYV_EIO);
  }
}

void clock_init(void) {
  uint64_t now = csr_read_time();

  g_ticks = 0;
  g_last_interrupt_time = 0;
  g_initialized = 1;

  csr_set_sie_bits(SIE_STIE);
  clock_program_next(now);

  log_printf("clock init: source=SBI timer interval=%lu next_deadline=%lu\n",
             (uint64_t)CLOCK_TICK_INTERVAL, g_next_deadline);
}

void clock_handle_interrupt(void) {
  uint64_t now = csr_read_time();

  if (!g_initialized) {
    error_log("clock_handle_interrupt before init", MYV_ESTATE);
    return;
  }

  ++g_ticks;
  g_last_interrupt_time = now;
  clock_program_next(now);
}

void clock_print_status(void) {
  log_printf("clock status:\n");
  log_printf("  ticks=%lu interval=%lu\n", g_ticks, (uint64_t)CLOCK_TICK_INTERVAL);
  if (g_last_interrupt_time == 0) {
    log_printf("  last_event=none yet\n");
  } else {
    log_printf("  last_event_time=%lu next_deadline=%lu\n",
               g_last_interrupt_time, g_next_deadline);
  }
  log_printf("  last_program_result=%lu (0 means SBI success)\n", g_last_program_result);
  log_printf("  boundary: timer interrupt uses SBI timer, not external IRQ controller\n");
}

uint64_t clock_tick_count(void) {
  return g_ticks;
}