#include "syscall.h"

long user_syscall3(unsigned long num, unsigned long arg0, unsigned long arg1, unsigned long arg2) {
  register unsigned long a0 __asm__("a0") = arg0;
  register unsigned long a1 __asm__("a1") = arg1;
  register unsigned long a2 __asm__("a2") = arg2;
  register unsigned long a7 __asm__("a7") = num;

  __asm__ volatile("ecall"
                   : "+r"(a0)
                   : "r"(a1), "r"(a2), "r"(a7)
                   : "memory");
  return (long)a0;
}

long user_write(int fd, const void *buf, unsigned long len) {
  return user_syscall3(USER_SYS_WRITE, (unsigned long)fd, (unsigned long)buf, len);
}

void user_exit(int code) {
  user_syscall3(USER_SYS_EXIT, (unsigned long)code, 0, 0);
  for (;;) {
  }
}

void user_yield(void) {
  (void)user_syscall3(USER_SYS_YIELD, 0, 0, 0);
}

int user_sleep_ticks(unsigned long ticks) {
  return (int)user_syscall3(USER_SYS_SLEEP, ticks, 0, 0);
}

int user_sleep_seconds(unsigned long seconds) {
  return user_sleep_ticks(seconds * USER_SLEEP_TICKS_PER_SECOND);
}
