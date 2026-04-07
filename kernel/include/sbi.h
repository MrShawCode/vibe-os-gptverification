#ifndef MYVIBEOS_SBI_H
#define MYVIBEOS_SBI_H

#include "types.h"

#define SBI_SUCCESS 0L

struct sbiret {
  long error;
  long value;
};

struct sbiret sbi_ecall(long ext, long fid, long arg0, long arg1, long arg2,
                        long arg3, long arg4, long arg5);
void sbi_console_putchar(int ch);
int sbi_console_getchar(void);
long sbi_set_timer(uint64_t next_event);
void sbi_shutdown(void);

#endif