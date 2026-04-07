#include "error.h"
#include "log.h"
#include "platform_irq.h"

#define PLATFORM_IRQ_MAX 16

static uint8_t g_enabled[PLATFORM_IRQ_MAX];
static uint64_t g_claim_count;
static uint64_t g_complete_count;
static uint32_t g_last_claim = PLATFORM_IRQ_NONE;
static uint32_t g_last_complete = PLATFORM_IRQ_NONE;
static int g_initialized;

void platform_irq_init(void) {
  unsigned i;

  for (i = 0; i < PLATFORM_IRQ_MAX; ++i) {
    g_enabled[i] = 0;
  }
  g_claim_count = 0;
  g_complete_count = 0;
  g_last_claim = PLATFORM_IRQ_NONE;
  g_last_complete = PLATFORM_IRQ_NONE;
  g_initialized = 1;

  log_printf("platform irq ctrl: initialized for external IRQs only, lines=%lu\n",
             (uint64_t)PLATFORM_IRQ_MAX);
}

int platform_irq_enable(unsigned irq) {
  if (!g_initialized) {
    return MYV_ESTATE;
  }
  if (irq >= PLATFORM_IRQ_MAX) {
    return MYV_ERANGE;
  }
  g_enabled[irq] = 1;
  return MYV_EOK;
}

int platform_irq_disable(unsigned irq) {
  if (!g_initialized) {
    return MYV_ESTATE;
  }
  if (irq >= PLATFORM_IRQ_MAX) {
    return MYV_ERANGE;
  }
  g_enabled[irq] = 0;
  return MYV_EOK;
}

uint32_t platform_irq_claim(void) {
  g_last_claim = PLATFORM_IRQ_NONE;
  ++g_claim_count;
  return PLATFORM_IRQ_NONE;
}

void platform_irq_complete(uint32_t irq) {
  g_last_complete = irq;
  ++g_complete_count;
}

void platform_irq_print_summary(void) {
  log_printf("platform irq controller summary:\n");
  log_printf("  role: external-device interrupt control only\n");
  log_printf("  initialized=%s lines=%lu\n", g_initialized ? "yes" : "no",
             (uint64_t)PLATFORM_IRQ_MAX);
  log_printf("  claims=%lu completes=%lu\n", g_claim_count, g_complete_count);
  if (g_last_claim == PLATFORM_IRQ_NONE) {
    log_printf("  last_claim=none\n");
  } else {
    log_printf("  last_claim=%lu\n", (uint64_t)g_last_claim);
  }
  if (g_last_complete == PLATFORM_IRQ_NONE) {
    log_printf("  last_complete=none\n");
  } else {
    log_printf("  last_complete=%lu\n", (uint64_t)g_last_complete);
  }
}