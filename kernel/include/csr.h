#ifndef MYVIBEOS_CSR_H
#define MYVIBEOS_CSR_H

#include "types.h"

static inline uint64_t csr_read_sstatus(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, sstatus" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_sepc(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, sepc" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_scause(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, scause" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_stval(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, stval" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_stvec(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, stvec" : "=r"(value));
  return value;
}

static inline void csr_write_stvec(uint64_t value) {
  __asm__ volatile("csrw stvec, %0" :: "r"(value));
}

static inline void csr_write_sscratch(uint64_t value) {
  __asm__ volatile("csrw sscratch, %0" :: "r"(value));
}

#endif