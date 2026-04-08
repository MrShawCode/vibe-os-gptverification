#include "syscall.h"

static unsigned long read_time(void) {
  unsigned long value;
  __asm__ volatile("csrr %0, time" : "=r"(value));
  return value;
}

int main(void) {
  volatile unsigned long acc = 1;
  unsigned long start = read_time();
  unsigned long target = start + 50000000UL;

  printf("bigloop: busy multiply-add loop for about 5 seconds, no voluntary yield\n");

  while ((long)(read_time() - target) < 0) {
    acc = acc * 1664525UL + 1013904223UL;
    acc ^= acc >> 7;
    acc += 3;
    acc = acc * 1103515245UL + 12345UL;
  }

  if (acc == 0) {
    printf("bigloop: accumulator reached zero unexpectedly\n");
  }
  printf("bigloop: completed busy loop and will exit now\n");
  return 0;
}
