#include <stdarg.h>

#include "console.h"
#include "format.h"
#include "panic.h"

static void panic_sink_putc(char ch, void *ctx) {
  (void)ctx;
  console_putc(ch);
}

void panic(const char *fmt, ...) {
  va_list args;

  console_write("\npanic: ");
  va_start(args, fmt);
  vformat_to(panic_sink_putc, 0, fmt, args);
  va_end(args);
  console_write("\n");

  for (;;) {
    __asm__ volatile("wfi");
  }
}

