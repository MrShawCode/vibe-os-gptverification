#include "csr.h"
#include "debug.h"
#include "error.h"
#include "log.h"
#include "mm.h"
#include "paging.h"

extern uint64_t __text_start;
extern uint64_t __text_end;
extern uint64_t __rodata_start;
extern uint64_t __rodata_end;
extern uint64_t __data_start;
extern uint64_t __data_end;
extern uint64_t __bss_start;
extern uint64_t __bss_end;
extern uint64_t __kernel_end;

#define SATP_MODE_SV39 8UL
#define SATP_MODE_SHIFT 60
#define PTE_V (1UL << 0)
#define PTE_R (1UL << 1)
#define PTE_W (1UL << 2)
#define PTE_X (1UL << 3)
#define PTE_A (1UL << 6)
#define PTE_D (1UL << 7)
#define PAGE_SHIFT 12UL
#define VPN_MASK 0x1ffUL

typedef uint64_t pte_t;

struct mmio_range {
  uint64_t start;
  uint64_t end;
};

static const struct mmio_range g_mmio_ranges[] = {
    {0x02000000UL, 0x02100000UL},
    {0x0c000000UL, 0x10000000UL},
    {0x10000000UL, 0x10100000UL},
};

static struct paging_info g_paging_info;
static pte_t *g_root_pt;

static uint64_t align_up(uint64_t value, uint64_t align) {
  return (value + align - 1) & ~(align - 1);
}

static uint64_t align_down(uint64_t value, uint64_t align) {
  return value & ~(align - 1);
}

static uint64_t pte_make_table(uint64_t pa) {
  return ((pa >> PAGE_SHIFT) << 10) | PTE_V;
}

static uint64_t pte_make_leaf(uint64_t pa, uint64_t flags) {
  return ((pa >> PAGE_SHIFT) << 10) | flags | PTE_V | PTE_A | PTE_D;
}

static pte_t *pte_next_table(pte_t *table, uint64_t va, int level, int create) {
  uint64_t index = (va >> (PAGE_SHIFT + 9UL * (uint64_t)level)) & VPN_MASK;
  pte_t entry = table[index];

  if ((entry & PTE_V) != 0) {
    return (pte_t *)(uintptr_t)(((entry >> 10) << PAGE_SHIFT));
  }
  if (!create) {
    return 0;
  }

  {
    uint64_t new_page = page_alloc();
    MYV_ASSERT(new_page != 0);
    table[index] = pte_make_table(new_page);
    return (pte_t *)(uintptr_t)new_page;
  }
}

static int paging_install_leaf(uint64_t va, uint64_t pa, uint64_t flags) {
  pte_t *l2 = g_root_pt;
  pte_t *l1 = pte_next_table(l2, va, 2, 1);
  pte_t *l0 = pte_next_table(l1, va, 1, 1);
  uint64_t index = (va >> PAGE_SHIFT) & VPN_MASK;

  if (l1 == 0 || l0 == 0) {
    return MYV_ESTATE;
  }
  if ((l0[index] & PTE_V) != 0) {
    return MYV_EEXIST;
  }

  l0[index] = pte_make_leaf(pa, flags);
  ++g_paging_info.mapped_pages;
  return MYV_EOK;
}

static int paging_map_identity_range(uint64_t start, uint64_t end, uint64_t flags) {
  uint64_t va;

  for (va = align_down(start, PAGE_SIZE); va < align_up(end, PAGE_SIZE); va += PAGE_SIZE) {
    int rc = paging_install_leaf(va, va, flags);
    if (rc != MYV_EOK && rc != MYV_EEXIST) {
      return rc;
    }
  }
  return MYV_EOK;
}

void paging_init(void) {
  const struct ram_info *ram = mm_get_ram_info();
  uint64_t root_page;
  size_t i;

  root_page = page_alloc();
  MYV_ASSERT(root_page != 0);
  g_root_pt = (pte_t *)(uintptr_t)root_page;

  g_paging_info.root_pt_pa = root_page;
  g_paging_info.mapped_pages = 0;
  g_paging_info.mmio_base = g_mmio_ranges[0].start;
  g_paging_info.mmio_end = g_mmio_ranges[2].end;
  g_paging_info.kernel_va_base = (uint64_t)(uintptr_t)&__text_start;
  g_paging_info.kernel_va_end = (uint64_t)(uintptr_t)&__kernel_end;
  g_paging_info.ram_identity_base = ram->ram_base;
  g_paging_info.ram_identity_end = ram->ram_end;
  g_paging_info.enabled = 0;
  g_paging_info.satp_value = 0;

  for (i = 0; i < sizeof(g_mmio_ranges) / sizeof(g_mmio_ranges[0]); ++i) {
    MYV_ASSERT(paging_map_identity_range(g_mmio_ranges[i].start,
                                         g_mmio_ranges[i].end,
                                         PAGING_PAGE_READ | PAGING_PAGE_WRITE) == MYV_EOK);
  }
  MYV_ASSERT(paging_map_identity_range((uint64_t)(uintptr_t)&__text_start,
                                       (uint64_t)(uintptr_t)&__text_end,
                                       PAGING_PAGE_READ | PAGING_PAGE_EXEC) == MYV_EOK);
  MYV_ASSERT(paging_map_identity_range((uint64_t)(uintptr_t)&__rodata_start,
                                       (uint64_t)(uintptr_t)&__rodata_end,
                                       PAGING_PAGE_READ) == MYV_EOK);
  MYV_ASSERT(paging_map_identity_range((uint64_t)(uintptr_t)&__data_start,
                                       (uint64_t)(uintptr_t)&__kernel_end,
                                       PAGING_PAGE_READ | PAGING_PAGE_WRITE) == MYV_EOK);
  MYV_ASSERT(paging_map_identity_range(ram->alloc_base,
                                       ram->alloc_end,
                                       PAGING_PAGE_READ | PAGING_PAGE_WRITE) == MYV_EOK);
  if (ram->dtb_size != 0) {
    MYV_ASSERT(paging_map_identity_range(ram->dtb_addr,
                                         ram->dtb_addr + ram->dtb_size,
                                         PAGING_PAGE_READ) == MYV_EOK);
  }

  log_printf("paging init: root_pt=0x%lx mapped_pages=%lu strategy=identity core + high-vaddr heap\n",
             g_paging_info.root_pt_pa, g_paging_info.mapped_pages);
}

void paging_enable(void) {
  uint64_t satp = (SATP_MODE_SV39 << SATP_MODE_SHIFT) |
                  (g_paging_info.root_pt_pa >> PAGE_SHIFT);

  csr_write_satp(satp);
  csr_sfence_vma();
  g_paging_info.satp_value = csr_read_satp();
  g_paging_info.enabled = ((g_paging_info.satp_value >> SATP_MODE_SHIFT) == SATP_MODE_SV39);

  log_printf("paging enable: satp=0x%lx enabled=%s\n",
             g_paging_info.satp_value,
             g_paging_info.enabled ? "yes" : "no");
}

int paging_map_kernel_page(uint64_t va, uint64_t pa, uint64_t flags) {
  int rc;

  if ((va & (PAGE_SIZE - 1)) != 0 || (pa & (PAGE_SIZE - 1)) != 0) {
    return MYV_EINVAL;
  }

  rc = paging_install_leaf(va, pa, flags);
  if (rc != MYV_EOK) {
    return rc;
  }

  if (g_paging_info.enabled) {
    csr_sfence_vma();
    g_paging_info.satp_value = csr_read_satp();
  }
  return MYV_EOK;
}

void paging_print_status(void) {
  uint64_t satp = csr_read_satp();
  uint64_t mode = satp >> SATP_MODE_SHIFT;

  log_printf("paging status:\n");
  log_printf("  satp=0x%lx mode=%s\n", satp, mode == SATP_MODE_SV39 ? "Sv39" : "bare/other");
  log_printf("  enabled=%s translation=%s\n",
             mode == SATP_MODE_SV39 ? "yes" : "no",
             "identity mapping for kernel core/MMIO plus dedicated high-vaddr heap region");
  log_printf("  root_pt_pa=0x%lx mapped_pages=%lu\n",
             g_paging_info.root_pt_pa, g_paging_info.mapped_pages);
  log_printf("  kernel layout: text RX [0x%lx,0x%lx) rodata R [0x%lx,0x%lx) data+bss RW [0x%lx,0x%lx)\n",
             (uint64_t)(uintptr_t)&__text_start, (uint64_t)(uintptr_t)&__text_end,
             (uint64_t)(uintptr_t)&__rodata_start, (uint64_t)(uintptr_t)&__rodata_end,
             (uint64_t)(uintptr_t)&__data_start, (uint64_t)(uintptr_t)&__kernel_end);
  log_printf("  kernel heap reservation: [0x%lx,0x%lx) grow=page-mapped on demand\n",
             (uint64_t)PAGING_KERNEL_HEAP_BASE, (uint64_t)PAGING_KERNEL_HEAP_END);
  log_printf("  mmio windows: timer-local [0x%lx,0x%lx) irq/virtio [0x%lx,0x%lx) uart/virtio [0x%lx,0x%lx)\n",
             g_mmio_ranges[0].start, g_mmio_ranges[0].end,
             g_mmio_ranges[1].start, g_mmio_ranges[1].end,
             g_mmio_ranges[2].start, g_mmio_ranges[2].end);
  log_printf("  future user VA convention: load [0x%lx,0x%lx) stack_top=0x%lx\n",
             (uint64_t)PAGING_USER_LOAD_BASE, (uint64_t)PAGING_USER_LOAD_END,
             (uint64_t)PAGING_USER_STACK_TOP);
  log_printf("  switch-over: satp written after page tables are built, then sfence.vma executed\n");
}

const struct paging_info *paging_get_info(void) {
  return &g_paging_info;
}