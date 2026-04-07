#include "debug.h"
#include "error.h"
#include "log.h"
#include "mm.h"
#include "string.h"

extern uint64_t __text_start;
extern uint64_t __kernel_end;

#define FDT_MAGIC 0xd00dfeedUL
#define FDT_BEGIN_NODE 0x1UL
#define FDT_END_NODE 0x2UL
#define FDT_PROP 0x3UL
#define FDT_NOP 0x4UL
#define FDT_END 0x9UL

struct fdt_header {
  uint32_t magic;
  uint32_t totalsize;
  uint32_t off_dt_struct;
  uint32_t off_dt_strings;
  uint32_t off_mem_rsvmap;
  uint32_t version;
  uint32_t last_comp_version;
  uint32_t boot_cpuid_phys;
  uint32_t size_dt_strings;
  uint32_t size_dt_struct;
};

struct fdt_prop {
  uint32_t len;
  uint32_t nameoff;
};

struct page_node {
  struct page_node *next;
};

static struct ram_info g_ram_info;
static struct page_node *g_free_list;

static uint32_t be32_to_cpu(uint32_t value) {
  return ((value & 0x000000ffU) << 24) |
         ((value & 0x0000ff00U) << 8) |
         ((value & 0x00ff0000U) >> 8) |
         ((value & 0xff000000U) >> 24);
}

static uint64_t read_be_cells(const uint32_t *cells, uint32_t count) {
  uint64_t value = 0;
  uint32_t i;

  for (i = 0; i < count; ++i) {
    value = (value << 32) | be32_to_cpu(cells[i]);
  }
  return value;
}

static uint64_t align_up(uint64_t value, uint64_t align) {
  return (value + align - 1) & ~(align - 1);
}

static uint64_t align_down(uint64_t value, uint64_t align) {
  return value & ~(align - 1);
}

static int ranges_overlap(uint64_t start_a, uint64_t end_a, uint64_t start_b, uint64_t end_b) {
  return start_a < end_b && start_b < end_a;
}

static int page_reserved(uint64_t page_addr, uint64_t page_end) {
  uint64_t kernel_start = align_down(g_ram_info.kernel_start, PAGE_SIZE);
  uint64_t kernel_end = align_up(g_ram_info.kernel_end, PAGE_SIZE);
  uint64_t dtb_start = align_down(g_ram_info.dtb_addr, PAGE_SIZE);
  uint64_t dtb_end = align_up(g_ram_info.dtb_addr + g_ram_info.dtb_size, PAGE_SIZE);

  if (ranges_overlap(page_addr, page_end, kernel_start, kernel_end)) {
    return 1;
  }
  if (g_ram_info.dtb_size != 0 && ranges_overlap(page_addr, page_end, dtb_start, dtb_end)) {
    return 1;
  }
  return 0;
}

static void page_push(uint64_t page_addr) {
  struct page_node *node = (struct page_node *)(uintptr_t)page_addr;
  node->next = g_free_list;
  g_free_list = node;
  ++g_ram_info.free_pages;
}

static void mm_use_fallback_ram(void) {
  g_ram_info.ram_base = RAM_FALLBACK_BASE;
  g_ram_info.ram_size = RAM_FALLBACK_SIZE;
  g_ram_info.ram_end = g_ram_info.ram_base + g_ram_info.ram_size;
  g_ram_info.used_fallback = 1;
}

static int parse_memory_from_dtb(uint64_t fdt_addr) {
  struct fdt_header *hdr = (struct fdt_header *)(uintptr_t)fdt_addr;
  uint32_t magic;
  uint32_t totalsize;
  uint32_t struct_off;
  uint32_t strings_off;
  uint32_t struct_size;
  uint32_t *p;
  uint32_t *struct_end;
  const char *strings;
  uint32_t addr_cells[16];
  uint32_t size_cells[16];
  uint32_t depth = 0;
  uint32_t current_addr_cells = 2;
  uint32_t current_size_cells = 2;
  int current_is_memory = 0;
  int found = 0;

  magic = be32_to_cpu(hdr->magic);
  if (magic != FDT_MAGIC) {
    return MYV_EINVAL;
  }

  totalsize = be32_to_cpu(hdr->totalsize);
  struct_off = be32_to_cpu(hdr->off_dt_struct);
  strings_off = be32_to_cpu(hdr->off_dt_strings);
  struct_size = be32_to_cpu(hdr->size_dt_struct);

  g_ram_info.dtb_addr = fdt_addr;
  g_ram_info.dtb_size = totalsize;
  g_ram_info.dtb_struct_offset = struct_off;
  g_ram_info.dtb_strings_offset = strings_off;

  p = (uint32_t *)(uintptr_t)(fdt_addr + struct_off);
  struct_end = (uint32_t *)(uintptr_t)(fdt_addr + struct_off + struct_size);
  strings = (const char *)(uintptr_t)(fdt_addr + strings_off);

  addr_cells[0] = 2;
  size_cells[0] = 2;

  while (p < struct_end) {
    uint32_t token = be32_to_cpu(*p++);

    if (token == FDT_BEGIN_NODE) {
      const char *name = (const char *)p;
      size_t name_len = strlen(name);

      ++depth;
      MYV_ASSERT(depth < 16);
      current_addr_cells = addr_cells[depth - 1];
      current_size_cells = size_cells[depth - 1];
      addr_cells[depth] = current_addr_cells;
      size_cells[depth] = current_size_cells;
      current_is_memory = (strncmp(name, "memory@", 7) == 0);
      p = (uint32_t *)((uintptr_t)p + align_up(name_len + 1, 4));
      continue;
    }

    if (token == FDT_END_NODE) {
      if (depth != 0) {
        --depth;
      }
      current_addr_cells = addr_cells[depth];
      current_size_cells = size_cells[depth];
      current_is_memory = 0;
      continue;
    }

    if (token == FDT_PROP) {
      struct fdt_prop *prop = (struct fdt_prop *)p;
      uint32_t len = be32_to_cpu(prop->len);
      uint32_t nameoff = be32_to_cpu(prop->nameoff);
      const char *name = strings + nameoff;
      const uint8_t *value = (const uint8_t *)(prop + 1);
      uint32_t *value_words = (uint32_t *)(prop + 1);
      uint32_t cell_count = current_addr_cells + current_size_cells;

      p = (uint32_t *)((uintptr_t)value + align_up(len, 4));

      if (strcmp(name, "#address-cells") == 0 && len >= 4) {
        current_addr_cells = be32_to_cpu(value_words[0]);
        addr_cells[depth] = current_addr_cells;
        continue;
      }
      if (strcmp(name, "#size-cells") == 0 && len >= 4) {
        current_size_cells = be32_to_cpu(value_words[0]);
        size_cells[depth] = current_size_cells;
        continue;
      }
      if (current_is_memory && strcmp(name, "device_type") == 0 && len >= 6) {
        current_is_memory = (strncmp((const char *)value, "memory", 6) == 0);
        continue;
      }
      if (current_is_memory && strcmp(name, "reg") == 0 && cell_count != 0 && len >= cell_count * 4) {
        g_ram_info.ram_base = read_be_cells(value_words, current_addr_cells);
        g_ram_info.ram_size = read_be_cells(value_words + current_addr_cells, current_size_cells);
        g_ram_info.ram_end = g_ram_info.ram_base + g_ram_info.ram_size;
        found = 1;
        break;
      }
      continue;
    }

    if (token == FDT_NOP) {
      continue;
    }

    if (token == FDT_END) {
      break;
    }

    return MYV_EINVAL;
  }

  return found ? MYV_EOK : MYV_ENODEV;
}

static void page_allocator_build(void) {
  uint64_t page;
  uint64_t alloc_base = align_up(g_ram_info.kernel_end, PAGE_SIZE);
  uint64_t alloc_end = align_down(g_ram_info.ram_end, PAGE_SIZE);

  g_free_list = 0;
  g_ram_info.alloc_base = alloc_base;
  g_ram_info.alloc_end = alloc_end;
  g_ram_info.total_pages = 0;
  g_ram_info.free_pages = 0;

  if (alloc_end <= alloc_base) {
    return;
  }

  for (page = alloc_base; page + PAGE_SIZE <= alloc_end; page += PAGE_SIZE) {
    ++g_ram_info.total_pages;
    if (page_reserved(page, page + PAGE_SIZE)) {
      continue;
    }
    page_push(page);
  }
}

void mm_init(uint64_t fdt_addr) {
  int rc;

  memset(&g_ram_info, 0, sizeof(g_ram_info));
  g_ram_info.kernel_start = (uint64_t)(uintptr_t)&__text_start;
  g_ram_info.kernel_end = (uint64_t)(uintptr_t)&__kernel_end;
  g_ram_info.dtb_addr = fdt_addr;

  rc = parse_memory_from_dtb(fdt_addr);
  if (rc != MYV_EOK) {
    mm_use_fallback_ram();
    g_ram_info.dtb_addr = fdt_addr;
    g_ram_info.dtb_size = 0;
    error_log("dtb ram parse fallback", rc);
  }

  page_allocator_build();
  log_printf("mm init: ram_base=0x%lx ram_size=0x%lx alloc_pages=%lu free_pages=%lu\n",
             g_ram_info.ram_base, g_ram_info.ram_size,
             g_ram_info.total_pages, g_ram_info.free_pages);
}

void mm_print_ram_info(void) {
  log_printf("ram info:\n");
  log_printf("  dtb addr=0x%lx size=0x%lx struct_off=0x%lx strings_off=0x%lx\n",
             g_ram_info.dtb_addr, g_ram_info.dtb_size,
             g_ram_info.dtb_struct_offset, g_ram_info.dtb_strings_offset);
  log_printf("  ram base=0x%lx size=0x%lx end=0x%lx\n",
             g_ram_info.ram_base, g_ram_info.ram_size, g_ram_info.ram_end);
  log_printf("  kernel image=[0x%lx, 0x%lx)\n",
             g_ram_info.kernel_start, g_ram_info.kernel_end);
  log_printf("  page allocator region=[0x%lx, 0x%lx) page_size=%lu\n",
             g_ram_info.alloc_base, g_ram_info.alloc_end, (uint64_t)PAGE_SIZE);
  log_printf("  total_pages=%lu free_pages=%lu fallback=%s\n",
             g_ram_info.total_pages, g_ram_info.free_pages,
             g_ram_info.used_fallback ? "yes" : "no");
  log_printf("  evolution: page allocator first, page tables later, heap not implemented here\n");
}

uint64_t page_alloc(void) {
  struct page_node *node;
  uint64_t page_addr;

  if (g_free_list == 0) {
    return 0;
  }

  node = g_free_list;
  g_free_list = node->next;
  --g_ram_info.free_pages;
  page_addr = (uint64_t)(uintptr_t)node;
  memset((void *)(uintptr_t)page_addr, 0, PAGE_SIZE);
  return page_addr;
}

int page_free(uint64_t page_addr) {
  if ((page_addr & (PAGE_SIZE - 1)) != 0) {
    return MYV_EINVAL;
  }
  if (page_addr < g_ram_info.alloc_base || page_addr >= g_ram_info.alloc_end) {
    return MYV_ERANGE;
  }
  if (page_reserved(page_addr, page_addr + PAGE_SIZE)) {
    return MYV_ESTATE;
  }

  page_push(page_addr);
  return MYV_EOK;
}

void mm_run_simple_memtest(void) {
  uint64_t pages[4];
  int i;

  log_printf("simplememtest: allocating 4 physical pages in fixed order\n");
  for (i = 0; i < 4; ++i) {
    pages[i] = page_alloc();
    log_printf("  alloc[%lu] = 0x%lx\n", (uint64_t)i, pages[i]);
    if (pages[i] == 0) {
      log_printf("simplememtest: allocation stopped early\n");
      return;
    }
  }

  log_printf("simplememtest: freeing 4 physical pages in reverse order\n");
  for (i = 3; i >= 0; --i) {
    int rc = page_free(pages[i]);
    log_printf("  free[%lu] = 0x%lx rc=%lu\n", (uint64_t)i, pages[i], (uint64_t)rc);
  }
  log_printf("simplememtest: done free_pages=%lu\n", g_ram_info.free_pages);
}

const struct ram_info *mm_get_ram_info(void) {
  return &g_ram_info;
}