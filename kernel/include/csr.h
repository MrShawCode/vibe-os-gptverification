#ifndef MYVIBEOS_CSR_H
#define MYVIBEOS_CSR_H

#include "types.h"

#define SSTATUS_SIE  (1UL << 1)
#define SSTATUS_SPIE (1UL << 5)
#define SSTATUS_SPP  (1UL << 8)
#define SSTATUS_SUM  (1UL << 18)
#define SIE_STIE     (1UL << 5)
#define SIE_SEIE     (1UL << 9)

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

static inline uint64_t csr_read_sie(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, sie" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_satp(void) {
  uint64_t value;
  __asm__ volatile("csrr %0, satp" : "=r"(value));
  return value;
}

static inline uint64_t csr_read_time(void) {
  uint64_t value;
  __asm__ volatile("rdtime %0" : "=r"(value));
  return value;
}

static inline void csr_write_stvec(uint64_t value) {
  __asm__ volatile("csrw stvec, %0" :: "r"(value));
}

static inline void csr_write_sscratch(uint64_t value) {
  __asm__ volatile("csrw sscratch, %0" :: "r"(value));
}

static inline void csr_write_satp(uint64_t value) {
  __asm__ volatile("csrw satp, %0" :: "r"(value));
}

static inline void csr_set_sstatus_bits(uint64_t mask) {
  __asm__ volatile("csrs sstatus, %0" :: "r"(mask));
}

static inline void csr_clear_sstatus_bits(uint64_t mask) {
  __asm__ volatile("csrc sstatus, %0" :: "r"(mask));
}

static inline void csr_set_sie_bits(uint64_t mask) {
  __asm__ volatile("csrs sie, %0" :: "r"(mask));
}

static inline void csr_clear_sie_bits(uint64_t mask) {
  __asm__ volatile("csrc sie, %0" :: "r"(mask));
}

static inline void csr_sfence_vma(void) {
  __asm__ volatile("sfence.vma zero, zero" ::: "memory");
}

#endif