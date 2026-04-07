#include "syscall.h"

static unsigned long user_strlen(const char *s) {
  unsigned long n = 0;
  while (s[n] != '\0') {
    ++n;
  }
  return n;
}

int printf(const char *fmt, ...) {
  va_list args;
  (void)args;

  va_start(args, fmt);
  va_end(args);
  return (int)user_write(1, fmt, user_strlen(fmt));
}