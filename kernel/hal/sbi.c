#include "sbi.h"

#define SBI_LEGACY_CONSOLE_PUTCHAR 0x1
#define SBI_LEGACY_CONSOLE_GETCHAR 0x2
#define SBI_EXT_TIME 0x54494D45
#define SBI_EXT_TIME_SET_TIMER 0x0
#define SBI_EXT_SRST 0x53525354
#define SBI_EXT_SRST_RESET 0x0
#define SBI_SRST_SHUTDOWN 0x0
#define SBI_SRST_REASON_NONE 0x0

struct sbiret sbi_ecall(long ext, long fid, long arg0, long arg1, long arg2,
                        long arg3, long arg4, long arg5) {
  register long a0 __asm__("a0") = arg0;
  register long a1 __asm__("a1") = arg1;
  register long a2 __asm__("a2") = arg2;
  register long a3 __asm__("a3") = arg3;
  register long a4 __asm__("a4") = arg4;
  register long a5 __asm__("a5") = arg5;
  register long a6 __asm__("a6") = fid;
  register long a7 __asm__("a7") = ext;

  __asm__ volatile("ecall"
                   : "+r"(a0), "+r"(a1)
                   : "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a6), "r"(a7)
                   : "memory");

  return (struct sbiret){.error = a0, .value = a1};
}

void sbi_console_putchar(int ch) {
  (void)sbi_ecall(SBI_LEGACY_CONSOLE_PUTCHAR, 0, ch, 0, 0, 0, 0, 0);
}

int sbi_console_getchar(void) {
  struct sbiret ret = sbi_ecall(SBI_LEGACY_CONSOLE_GETCHAR, 0, 0, 0, 0, 0, 0, 0);
  return (int)ret.error;
}

long sbi_set_timer(uint64_t next_event) {
  struct sbiret ret = sbi_ecall(SBI_EXT_TIME, SBI_EXT_TIME_SET_TIMER,
                                (long)next_event, (long)(next_event >> 32),
                                0, 0, 0, 0);
  return ret.error;
}

void sbi_shutdown(void) {
  (void)sbi_ecall(SBI_EXT_SRST, SBI_EXT_SRST_RESET, SBI_SRST_SHUTDOWN,
                  SBI_SRST_REASON_NONE, 0, 0, 0, 0);
  for (;;) {
    __asm__ volatile("wfi");
  }
}