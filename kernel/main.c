#include "block.h"
#include "boot.h"
#include "clock.h"
#include "console.h"
#include "debug.h"
#include "device.h"
#include "fat32.h"
#include "heap.h"
#include "irq.h"
#include "log.h"
#include "mm.h"
#include "net.h"
#include "paging.h"
#include "proc.h"
#include "shell.h"
#include "trap.h"
#include "vfs.h"

void kernel_main(uint64_t hartid, uint64_t fdt_addr) {
  console_init();
  log_init();

  log_printf("MyVibeOS stage7.1 booting via OpenSBI console\n");
  log_printf("boot summary: hartid=%lu fdt=0x%lx\n", hartid, fdt_addr);
  log_printf("console path: SBI legacy console only (no UART/MMIO)\n");

  trap_init();
  mm_init(fdt_addr);
  paging_init();
  paging_enable();
  heap_init();
  blk_init();
  devmgr_init();
  net_init();
  fat_init();
  vfs_init();
  proc_init();
  irq_init();
  clock_init();
  irq_enable_cpu();

  MYV_ASSERT(CLOCK_TICK_INTERVAL == 1000000UL);
  log_printf("\n");

  if (proc_boot_user_shell() != 0) {
    log_printf("user shell boot failed; falling back to kernel shell\n");
  } else {
    log_printf("user shell session ended; kernel shell remains available as fallback\n");
  }
  shell_run(hartid, fdt_addr);
}
