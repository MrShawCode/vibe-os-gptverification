#ifndef MYVIBEOS_MM_H
#define MYVIBEOS_MM_H

#include "types.h"

#define PAGE_SIZE 4096UL
#define RAM_FALLBACK_BASE 0x80000000UL
#define RAM_FALLBACK_SIZE (128UL * 1024UL * 1024UL)

struct ram_info {
  uint64_t dtb_addr;
  uint64_t dtb_size;
  uint64_t dtb_struct_offset;
  uint64_t dtb_strings_offset;
  uint64_t ram_base;
  uint64_t ram_size;
  uint64_t ram_end;
  uint64_t kernel_start;
  uint64_t kernel_end;
  uint64_t alloc_base;
  uint64_t alloc_end;
  uint64_t total_pages;
  uint64_t free_pages;
  int used_fallback;
};

void mm_init(uint64_t fdt_addr);
void mm_print_ram_info(void);
uint64_t page_alloc(void);
int page_free(uint64_t page_addr);
void mm_run_simple_memtest(void);
const struct ram_info *mm_get_ram_info(void);

#endif