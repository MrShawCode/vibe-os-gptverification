#ifndef MYVIBEOS_HEAP_H
#define MYVIBEOS_HEAP_H

#include "types.h"

struct heap_info {
  uint64_t heap_base;
  uint64_t heap_end;
  uint64_t heap_break;
  uint64_t mapped_pages;
  uint64_t bytes_in_use;
  uint64_t peak_bytes_in_use;
  uint64_t allocation_count;
  uint64_t free_count;
  uint64_t expansion_count;
};

void heap_init(void);
void *kmalloc(size_t size);
void kfree(void *ptr);
void heap_print_status(void);
void heap_run_test(void);
const struct heap_info *heap_get_info(void);

#endif