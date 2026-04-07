#include <stdarg.h>

#include "log.h"
#include "panic.h"

void panic(const char *fmt, ...) {
  va_list args;

  log_write("\npanic: ");
  va_start(args, fmt);
  log_vprintf(fmt, args);
  va_end(args);
  log_write("\n");

  for (;;) {
    __asm__ volatile("wfi");
  }
}