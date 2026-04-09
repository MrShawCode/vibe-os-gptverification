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

int user_fork(void) {
  return (int)user_syscall3(USER_SYS_FORK, 0, 0, 0);
}

int user_sem_init(int sem_id, int value) {
  return (int)user_syscall3(USER_SYS_SEM_INIT, (unsigned long)sem_id, (unsigned long)value, 0);
}

int user_sem_wait(int sem_id) {
  return (int)user_syscall3(USER_SYS_SEM_WAIT, (unsigned long)sem_id, 0, 0);
}

int user_sem_post(int sem_id) {
  return (int)user_syscall3(USER_SYS_SEM_POST, (unsigned long)sem_id, 0, 0);
}

int user_pc_produce_reserve(void) {
  return (int)user_syscall3(USER_SYS_PC_PRODUCE_RESERVE, 0, 0, 0);
}

int user_pc_buffer_put(int item) {
  return (int)user_syscall3(USER_SYS_PC_BUFFER_PUT, (unsigned long)item, 0, 0);
}

int user_pc_buffer_get(void) {
  return (int)user_syscall3(USER_SYS_PC_BUFFER_GET, 0, 0, 0);
}

int user_pc_consume_commit(int item) {
  return (int)user_syscall3(USER_SYS_PC_CONSUME_COMMIT, (unsigned long)item, 0, 0);
}

int user_pc_should_stop(void) {
  return (int)user_syscall3(USER_SYS_PC_SHOULD_STOP, 0, 0, 0);
}

int user_pc_claim_role(void) {
  return (int)user_syscall3(USER_SYS_PC_CLAIM_ROLE, 0, 0, 0);
}

int user_getc(void) {
  return (int)user_syscall3(USER_SYS_GETC, 0, 0, 0);
}

int user_ls(const char *path) {
  return (int)user_syscall3(USER_SYS_LS, (unsigned long)path, 0, 0);
}

int user_cat(const char *path) {
  return (int)user_syscall3(USER_SYS_CAT, (unsigned long)path, 0, 0);
}

int user_run(const char *path) {
  return (int)user_syscall3(USER_SYS_RUN, (unsigned long)path, 0, 0);
}

int user_fsck(void) {
  return (int)user_syscall3(USER_SYS_FSCK, 0, 0, 0);
}

void user_shutdown(void) {
  (void)user_syscall3(USER_SYS_SHUTDOWN, 0, 0, 0);
  for (;;) {
  }
}

int user_devplan(void) {
  return (int)user_syscall3(USER_SYS_DEVPLAN, 0, 0, 0);
}

int user_netdev(void) {
  return (int)user_syscall3(USER_SYS_NETDEV, 0, 0, 0);
}

int user_netinfo(void) {
  return (int)user_syscall3(USER_SYS_NETINFO, 0, 0, 0);
}

int user_netstat(void) {
  return (int)user_syscall3(USER_SYS_NETSTAT, 0, 0, 0);
}

int user_ipconfig(const char *ifname, const char *ipv4, const char *netmask) {
  return (int)user_syscall3(USER_SYS_IPCONFIG, (unsigned long)ifname, (unsigned long)ipv4, (unsigned long)netmask);
}

int user_ping(const char *dest_ipv4, unsigned long count) {
  return (int)user_syscall3(USER_SYS_PING, (unsigned long)dest_ipv4, count, 0);
}

int user_devdiag(void) {
  return (int)user_syscall3(USER_SYS_DEVDIAG, 0, 0, 0);
}

int user_netfuture(void) {
  return (int)user_syscall3(USER_SYS_NETFUTURE, 0, 0, 0);
}
