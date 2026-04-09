#ifndef MYVIBEOS_USER_SYSCALL_H
#define MYVIBEOS_USER_SYSCALL_H

#include <stdarg.h>

#define USER_SYS_WRITE 1UL
#define USER_SYS_EXIT  2UL
#define USER_SYS_YIELD 3UL
#define USER_SYS_SLEEP 4UL
#define USER_SYS_FORK  5UL
#define USER_SYS_SEM_INIT 6UL
#define USER_SYS_SEM_WAIT 7UL
#define USER_SYS_SEM_POST 8UL
#define USER_SYS_PC_PRODUCE_RESERVE 9UL
#define USER_SYS_PC_BUFFER_PUT 10UL
#define USER_SYS_PC_BUFFER_GET 11UL
#define USER_SYS_PC_CONSUME_COMMIT 12UL
#define USER_SYS_PC_SHOULD_STOP 13UL
#define USER_SYS_PC_CLAIM_ROLE 14UL
#define USER_SYS_GETC 15UL
#define USER_SYS_LS 16UL
#define USER_SYS_CAT 17UL
#define USER_SYS_RUN 18UL
#define USER_SYS_FSCK 19UL
#define USER_SYS_SHUTDOWN 20UL
#define USER_SYS_DEVPLAN 21UL
#define USER_SYS_NETDEV 22UL
#define USER_SYS_NETINFO 23UL
#define USER_SYS_NETSTAT 24UL
#define USER_SYS_IPCONFIG 25UL
#define USER_SYS_PING 26UL
#define USER_SYS_DEVDIAG 27UL
#define USER_SYS_NETFUTURE 28UL

#define USER_SLEEP_TICKS_PER_SECOND 10UL

long user_syscall3(unsigned long num, unsigned long arg0, unsigned long arg1, unsigned long arg2);
long user_write(int fd, const void *buf, unsigned long len);
void user_exit(int code);
void user_yield(void);
int user_sleep_ticks(unsigned long ticks);
int user_sleep_seconds(unsigned long seconds);
int user_fork(void);
int user_sem_init(int sem_id, int value);
int user_sem_wait(int sem_id);
int user_sem_post(int sem_id);
int user_pc_produce_reserve(void);
int user_pc_buffer_put(int item);
int user_pc_buffer_get(void);
int user_pc_consume_commit(int item);
int user_pc_should_stop(void);
int user_pc_claim_role(void);
int user_getc(void);
int user_ls(const char *path);
int user_cat(const char *path);
int user_run(const char *path);
int user_fsck(void);
void user_shutdown(void);
int user_devplan(void);
int user_netdev(void);
int user_netinfo(void);
int user_netstat(void);
int user_ipconfig(const char *ifname, const char *ipv4, const char *netmask);
int user_ping(const char *dest_ipv4, unsigned long count);
int user_devdiag(void);
int user_netfuture(void);
int printf(const char *fmt, ...);

#endif
