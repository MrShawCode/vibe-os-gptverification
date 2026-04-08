#ifndef MYVIBEOS_USER_SYSCALL_H
#define MYVIBEOS_USER_SYSCALL_H

#include <stdarg.h>

#define USER_SYS_WRITE 1UL
#define USER_SYS_EXIT  2UL
#define USER_SYS_YIELD 3UL
#define USER_SYS_SLEEP 4UL
#define USER_SLEEP_TICKS_PER_SECOND 10UL

long user_syscall3(unsigned long num, unsigned long arg0, unsigned long arg1, unsigned long arg2);
long user_write(int fd, const void *buf, unsigned long len);
void user_exit(int code);
void user_yield(void);
int user_sleep_ticks(unsigned long ticks);
int user_sleep_seconds(unsigned long seconds);
int printf(const char *fmt, ...);

#endif
