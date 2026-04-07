#include "debug.h"
#include "heap.h"
#include "log.h"
#include "mm.h"
#include "paging.h"
#include "string.h"

#define HEAP_ALIGNMENT 16UL
#define HEAP_TEST_OBJECTS 7UL

struct heap_block {
  uint64_t span_bytes;
  uint64_t payload_bytes;
  uint64_t used;
  struct heap_block *prev;
  struct heap_block *next;
};

static struct heap_info g_heap_info;
static struct heap_block *g_heap_head;
static struct heap_block *g_heap_tail;

static uint64_t align_up_u64(uint64_t value, uint64_t align) {
  return (value + align - 1) & ~(align - 1);
}

static uint64_t heap_block_payload_capacity(const struct heap_block *block) {
  return block->span_bytes - (uint64_t)sizeof(struct heap_block);
}

static int heap_blocks_adjacent(const struct heap_block *left, const struct heap_block *right) {
  return (uint64_t)(uintptr_t)left + left->span_bytes == (uint64_t)(uintptr_t)right;
}

static struct heap_block *heap_merge_with_next(struct heap_block *block) {
  struct heap_block *next = block->next;

  if (next == 0 || next->used || !heap_blocks_adjacent(block, next)) {
    return block;
  }

  block->span_bytes += next->span_bytes;
  block->next = next->next;
  if (block->next != 0) {
    block->next->prev = block;
  } else {
    g_heap_tail = block;
  }
  return block;
}

static void heap_split_block(struct heap_block *block, uint64_t payload_bytes) {
  uint64_t aligned_payload = align_up_u64(payload_bytes, HEAP_ALIGNMENT);
  uint64_t wanted_span = aligned_payload + (uint64_t)sizeof(struct heap_block);
  uint64_t remaining = block->span_bytes - wanted_span;

  if (remaining < (uint64_t)sizeof(struct heap_block) + HEAP_ALIGNMENT) {
    return;
  }

  {
    struct heap_block *tail = (struct heap_block *)(uintptr_t)((uint64_t)(uintptr_t)block + wanted_span);

    tail->span_bytes = remaining;
    tail->payload_bytes = 0;
    tail->used = 0;
    tail->prev = block;
    tail->next = block->next;
    if (tail->next != 0) {
      tail->next->prev = tail;
    } else {
      g_heap_tail = tail;
    }

    block->span_bytes = wanted_span;
    block->next = tail;
  }
}

static struct heap_block *heap_extend(uint64_t min_payload_bytes) {
  uint64_t needed_span = align_up_u64(min_payload_bytes + (uint64_t)sizeof(struct heap_block), PAGE_SIZE);
  uint64_t start = g_heap_info.heap_break;
  uint64_t va;

  if (start + needed_span > g_heap_info.heap_end) {
    return 0;
  }

  for (va = start; va < start + needed_span; va += PAGE_SIZE) {
    uint64_t page = page_alloc();
    int rc;

    if (page == 0) {
      return 0;
    }

    rc = paging_map_kernel_page(va, page, PAGING_PAGE_READ | PAGING_PAGE_WRITE);
    MYV_ASSERT(rc == 0);
  }

  g_heap_info.heap_break += needed_span;
  g_heap_info.mapped_pages += needed_span / PAGE_SIZE;
  ++g_heap_info.expansion_count;

  {
    struct heap_block *block = (struct heap_block *)(uintptr_t)start;
    block->span_bytes = needed_span;
    block->payload_bytes = 0;
    block->used = 0;
    block->prev = g_heap_tail;
    block->next = 0;

    if (g_heap_tail != 0) {
      g_heap_tail->next = block;
    } else {
      g_heap_head = block;
    }
    g_heap_tail = block;

    if (block->prev != 0 && !block->prev->used && heap_blocks_adjacent(block->prev, block)) {
      return heap_merge_with_next(block->prev);
    }
    return block;
  }
}

void heap_init(void) {
  memset(&g_heap_info, 0, sizeof(g_heap_info));
  g_heap_info.heap_base = PAGING_KERNEL_HEAP_BASE;
  g_heap_info.heap_end = PAGING_KERNEL_HEAP_END;
  g_heap_info.heap_break = PAGING_KERNEL_HEAP_BASE;
  g_heap_head = 0;
  g_heap_tail = 0;

  log_printf("heap init: region=[0x%lx,0x%lx) policy=high-vaddr kmalloc via page allocator + Sv39 mapping\n",
             g_heap_info.heap_base, g_heap_info.heap_end);
}

void *kmalloc(size_t size) {
  uint64_t payload_bytes;
  struct heap_block *block;

  if (size == 0) {
    return 0;
  }

  payload_bytes = align_up_u64((uint64_t)size, HEAP_ALIGNMENT);

  for (block = g_heap_head; block != 0; block = block->next) {
    if (!block->used && heap_block_payload_capacity(block) >= payload_bytes) {
      heap_split_block(block, payload_bytes);
      block->used = 1;
      block->payload_bytes = payload_bytes;
      ++g_heap_info.allocation_count;
      g_heap_info.bytes_in_use += block->payload_bytes;
      if (g_heap_info.bytes_in_use > g_heap_info.peak_bytes_in_use) {
        g_heap_info.peak_bytes_in_use = g_heap_info.bytes_in_use;
      }
      return (void *)(uintptr_t)((uint64_t)(uintptr_t)block + (uint64_t)sizeof(struct heap_block));
    }
  }

  block = heap_extend(payload_bytes);
  if (block == 0) {
    return 0;
  }

  heap_split_block(block, payload_bytes);
  block->used = 1;
  block->payload_bytes = payload_bytes;
  ++g_heap_info.allocation_count;
  g_heap_info.bytes_in_use += block->payload_bytes;
  if (g_heap_info.bytes_in_use > g_heap_info.peak_bytes_in_use) {
    g_heap_info.peak_bytes_in_use = g_heap_info.bytes_in_use;
  }
  return (void *)(uintptr_t)((uint64_t)(uintptr_t)block + (uint64_t)sizeof(struct heap_block));
}

void kfree(void *ptr) {
  struct heap_block *block;

  if (ptr == 0) {
    return;
  }

  block = (struct heap_block *)(uintptr_t)((uint64_t)(uintptr_t)ptr - (uint64_t)sizeof(struct heap_block));
  MYV_ASSERT(block->used != 0);
  MYV_ASSERT((uint64_t)(uintptr_t)ptr >= g_heap_info.heap_base);
  MYV_ASSERT((uint64_t)(uintptr_t)ptr < g_heap_info.heap_break);

  block->used = 0;
  g_heap_info.bytes_in_use -= block->payload_bytes;
  block->payload_bytes = 0;
  ++g_heap_info.free_count;

  block = heap_merge_with_next(block);
  if (block->prev != 0 && !block->prev->used) {
    heap_merge_with_next(block->prev);
  }
}

void heap_print_status(void) {
  struct heap_block *block;
  uint64_t free_blocks = 0;
  uint64_t free_payload_bytes = 0;
  uint64_t live_blocks = 0;

  for (block = g_heap_head; block != 0; block = block->next) {
    if (block->used) {
      ++live_blocks;
      continue;
    }
    ++free_blocks;
    free_payload_bytes += heap_block_payload_capacity(block);
  }

  log_printf("heap status:\n");
  log_printf("  region=[0x%lx,0x%lx) break=0x%lx mapped_pages=%lu expansions=%lu\n",
             g_heap_info.heap_base, g_heap_info.heap_end,
             g_heap_info.heap_break, g_heap_info.mapped_pages, g_heap_info.expansion_count);
  log_printf("  bytes_in_use=%lu peak=%lu live_blocks=%lu free_blocks=%lu free_payload=%lu\n",
             g_heap_info.bytes_in_use, g_heap_info.peak_bytes_in_use,
             live_blocks, free_blocks, free_payload_bytes);
  log_printf("  bottom layer: physical pages come from page_alloc(), small objects come from kmalloc() only\n");
}

void heap_run_test(void) {
  static const uint64_t k_sizes[HEAP_TEST_OBJECTS] = {16, 4, 2, 8, 4, 6, 28};
  void *ptrs[HEAP_TEST_OBJECTS];
  uint64_t released_bytes = 0;
  uint64_t i;

  log_printf("heaptest: allocating 7 small objects from the formal kernel heap\n");
  for (i = 0; i < HEAP_TEST_OBJECTS; ++i) {
    ptrs[i] = kmalloc((size_t)k_sizes[i]);
    log_printf("  alloc[%lu] size=%lu addr=0x%lx\n",
               i, k_sizes[i], (uint64_t)(uintptr_t)ptrs[i]);
    MYV_ASSERT(ptrs[i] != 0);
  }
  heap_print_status();

  log_printf("heaptest: freeing the 7 objects in reverse order\n");
  for (i = HEAP_TEST_OBJECTS; i > 0; --i) {
    uint64_t index = i - 1;
    released_bytes += align_up_u64(k_sizes[index], HEAP_ALIGNMENT);
    kfree(ptrs[index]);
    log_printf("  free[%lu] addr=0x%lx size=%lu\n",
               index, (uint64_t)(uintptr_t)ptrs[index], k_sizes[index]);
  }
  log_printf("heaptest: released reusable object space=%lu across %lu objects\n",
             released_bytes, (uint64_t)HEAP_TEST_OBJECTS);
  heap_print_status();
}

const struct heap_info *heap_get_info(void) {
  return &g_heap_info;
}