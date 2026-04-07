#ifndef MYVIBEOS_PAGING_H
#define MYVIBEOS_PAGING_H

#include "types.h"

#define PAGING_MMIO_BASE 0x00000000UL
#define PAGING_MMIO_END  0x40000000UL
#define PAGING_USER_LOAD_BASE 0x0000000040000000UL
#define PAGING_USER_LOAD_END  0x0000000080000000UL
#define PAGING_USER_STACK_TOP 0x0000003ffffff000UL
#define PAGING_KERNEL_HEAP_BASE 0xffffffc040000000UL
#define PAGING_KERNEL_HEAP_SIZE (16UL * 1024UL * 1024UL)
#define PAGING_KERNEL_HEAP_END  (PAGING_KERNEL_HEAP_BASE + PAGING_KERNEL_HEAP_SIZE)

#define PAGING_PAGE_READ  (1UL << 1)
#define PAGING_PAGE_WRITE (1UL << 2)
#define PAGING_PAGE_EXEC  (1UL << 3)
#define PAGING_PAGE_USER  (1UL << 4)

struct paging_info {
  uint64_t satp_value;
  uint64_t root_pt_pa;
  uint64_t mapped_pages;
  uint64_t mmio_base;
  uint64_t mmio_end;
  uint64_t kernel_va_base;
  uint64_t kernel_va_end;
  uint64_t ram_identity_base;
  uint64_t ram_identity_end;
  int enabled;
};

void paging_init(void);
void paging_enable(void);
int paging_map_kernel_page(uint64_t va, uint64_t pa, uint64_t flags);
void paging_print_status(void);
const struct paging_info *paging_get_info(void);

#endif