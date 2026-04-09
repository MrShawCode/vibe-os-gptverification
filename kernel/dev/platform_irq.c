#include "error.h"
#include "log.h"
#include "platform_irq.h"

#define PLATFORM_IRQ_MAX 16U
#define PLIC_BASE 0x0c000000UL
#define PLIC_PRIORITY_BASE (PLIC_BASE + 0x000000UL)
#define PLIC_ENABLE_BASE   (PLIC_BASE + 0x002000UL)
#define PLIC_CONTEXT_BASE  (PLIC_BASE + 0x200000UL)
#define PLIC_SMODE_CONTEXT 1UL
#define PLIC_ENABLE_STRIDE 0x80UL
#define PLIC_CONTEXT_STRIDE 0x1000UL
#define PLIC_THRESHOLD_REG (PLIC_CONTEXT_BASE + PLIC_SMODE_CONTEXT * PLIC_CONTEXT_STRIDE + 0x0UL)
#define PLIC_CLAIM_REG     (PLIC_CONTEXT_BASE + PLIC_SMODE_CONTEXT * PLIC_CONTEXT_STRIDE + 0x4UL)
#define PLIC_ENABLE_REG    (PLIC_ENABLE_BASE + PLIC_SMODE_CONTEXT * PLIC_ENABLE_STRIDE)

static uint8_t g_enabled[PLATFORM_IRQ_MAX + 1U];
static uint64_t g_claim_count;
static uint64_t g_complete_count;
static uint32_t g_last_claim = PLATFORM_IRQ_NONE;
static uint32_t g_last_complete = PLATFORM_IRQ_NONE;
static int g_initialized;

static uint32_t plic_read32(uint64_t addr) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)addr;
  return *reg;
}

static void plic_write32(uint64_t addr, uint32_t value) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)addr;
  *reg = value;
}

static void plic_set_enable(unsigned irq, int enabled) {
  uint32_t bits = plic_read32(PLIC_ENABLE_REG);
  uint32_t mask = 1U << irq;

  if (enabled) {
    bits |= mask;
  } else {
    bits &= ~mask;
  }
  plic_write32(PLIC_ENABLE_REG, bits);
}

void platform_irq_init(void) {
  unsigned i;

  for (i = 0; i <= PLATFORM_IRQ_MAX; ++i) {
    g_enabled[i] = 0;
  }
  g_claim_count = 0;
  g_complete_count = 0;
  g_last_claim = PLATFORM_IRQ_NONE;
  g_last_complete = PLATFORM_IRQ_NONE;
  g_initialized = 1;

  plic_write32(PLIC_ENABLE_REG, 0);
  plic_write32(PLIC_THRESHOLD_REG, 0);
  for (i = 1; i <= PLATFORM_IRQ_MAX; ++i) {
    plic_write32(PLIC_PRIORITY_BASE + (uint64_t)i * 4UL, 1U);
  }

  log_printf("platform irq ctrl: plic initialized for external IRQs only, lines=%lu context=s-mode/hart0\n",
             (uint64_t)PLATFORM_IRQ_MAX);
}

int platform_irq_enable(unsigned irq) {
  if (!g_initialized) {
    return MYV_ESTATE;
  }
  if (irq == 0 || irq > PLATFORM_IRQ_MAX) {
    return MYV_ERANGE;
  }
  g_enabled[irq] = 1;
  plic_set_enable(irq, 1);
  return MYV_EOK;
}

int platform_irq_disable(unsigned irq) {
  if (!g_initialized) {
    return MYV_ESTATE;
  }
  if (irq == 0 || irq > PLATFORM_IRQ_MAX) {
    return MYV_ERANGE;
  }
  g_enabled[irq] = 0;
  plic_set_enable(irq, 0);
  return MYV_EOK;
}

uint32_t platform_irq_claim(void) {
  uint32_t irq = plic_read32(PLIC_CLAIM_REG);
  g_last_claim = irq == 0 ? PLATFORM_IRQ_NONE : irq;
  ++g_claim_count;
  return irq == 0 ? PLATFORM_IRQ_NONE : irq;
}

void platform_irq_complete(uint32_t irq) {
  if (irq != PLATFORM_IRQ_NONE) {
    plic_write32(PLIC_CLAIM_REG, irq);
  }
  g_last_complete = irq;
  ++g_complete_count;
}

void platform_irq_print_summary(void) {
  log_printf("platform irq controller summary:\n");
  log_printf("  role: external-device interrupt control only via QEMU virt PLIC\n");
  log_printf("  initialized=%s lines=%lu enable_reg=0x%lx threshold=0x%lx\n",
             g_initialized ? "yes" : "no",
             (uint64_t)PLATFORM_IRQ_MAX,
             (uint64_t)PLIC_ENABLE_REG,
             (uint64_t)PLIC_THRESHOLD_REG);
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
