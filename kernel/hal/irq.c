#include "csr.h"
#include "debug.h"
#include "error.h"
#include "irq.h"
#include "log.h"
#include "platform_irq.h"

struct irq_desc {
  const char *name;
  irq_handler_t handler;
  void *ctx;
  uint8_t registered;
  uint8_t enabled;
};

static struct irq_desc g_irq_desc[IRQ_MAX_SOURCES];
static uint64_t g_external_dispatches;
static uint64_t g_spurious_external;

void irq_init(void) {
  unsigned i;

  for (i = 0; i < IRQ_MAX_SOURCES; ++i) {
    g_irq_desc[i].name = 0;
    g_irq_desc[i].handler = 0;
    g_irq_desc[i].ctx = 0;
    g_irq_desc[i].registered = 0;
    g_irq_desc[i].enabled = 0;
  }

  platform_irq_init();
  csr_set_sie_bits(SIE_SEIE);
  g_external_dispatches = 0;
  g_spurious_external = 0;

  log_printf("irq init: generic layer ready, external interrupts routed to platform layer\n");
}

int irq_register(unsigned irq, const char *name, irq_handler_t handler, void *ctx) {
  if (irq >= IRQ_MAX_SOURCES) {
    return MYV_ERANGE;
  }
  if (handler == 0 || name == 0) {
    return MYV_EINVAL;
  }
  if (g_irq_desc[irq].registered) {
    return MYV_EEXIST;
  }

  g_irq_desc[irq].name = name;
  g_irq_desc[irq].handler = handler;
  g_irq_desc[irq].ctx = ctx;
  g_irq_desc[irq].registered = 1;
  g_irq_desc[irq].enabled = 0;
  return MYV_EOK;
}

int irq_enable(unsigned irq) {
  int rc;

  if (irq >= IRQ_MAX_SOURCES) {
    return MYV_ERANGE;
  }
  if (!g_irq_desc[irq].registered) {
    return MYV_ENODEV;
  }

  rc = platform_irq_enable(irq);
  if (rc != MYV_EOK) {
    return rc;
  }

  g_irq_desc[irq].enabled = 1;
  return MYV_EOK;
}

int irq_disable(unsigned irq) {
  int rc;

  if (irq >= IRQ_MAX_SOURCES) {
    return MYV_ERANGE;
  }
  if (!g_irq_desc[irq].registered) {
    return MYV_ENODEV;
  }

  rc = platform_irq_disable(irq);
  if (rc != MYV_EOK) {
    return rc;
  }

  g_irq_desc[irq].enabled = 0;
  return MYV_EOK;
}

void irq_enable_cpu(void) {
  csr_set_sstatus_bits(SSTATUS_SIE);
  log_printf("irq cpu: sstatus.SIE enabled, sie=0x%lx\n", csr_read_sie());
}

void irq_handle_external_interrupt(void) {
  uint32_t irq = platform_irq_claim();

  ++g_external_dispatches;
  if (irq == PLATFORM_IRQ_NONE) {
    ++g_spurious_external;
    return;
  }
  if (irq >= IRQ_MAX_SOURCES || !g_irq_desc[irq].registered || !g_irq_desc[irq].enabled) {
    ++g_spurious_external;
    platform_irq_complete(irq);
    return;
  }

  g_irq_desc[irq].handler(irq, g_irq_desc[irq].ctx);
  platform_irq_complete(irq);
}

void irq_print_status(void) {
  unsigned i;
  int any = 0;

  log_printf("irq status:\n");
  log_printf("  cpu sie=0x%lx sstatus=0x%lx\n", csr_read_sie(), csr_read_sstatus());
  log_printf("  external dispatches=%lu spurious=%lu\n", g_external_dispatches, g_spurious_external);
  log_printf("  registered IRQ lines:\n");

  for (i = 0; i < IRQ_MAX_SOURCES; ++i) {
    if (!g_irq_desc[i].registered) {
      continue;
    }
    any = 1;
    log_printf("    irq%lu name=%s enabled=%s\n", (uint64_t)i, g_irq_desc[i].name,
               g_irq_desc[i].enabled ? "yes" : "no");
  }

  if (!any) {
    log_printf("    none registered yet\n");
  }

  platform_irq_print_summary();
}