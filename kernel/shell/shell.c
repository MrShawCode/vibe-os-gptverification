#include "block.h"
#include "clock.h"
#include "console.h"
#include "device.h"
#include "fat32.h"
#include "heap.h"
#include "irq.h"
#include "log.h"
#include "mm.h"
#include "net.h"
#include "paging.h"
#include "proc.h"
#include "sbi.h"
#include "shell.h"
#include "string.h"
#include "trap.h"
#include "uapp.h"
#include "vfs.h"

#define SHELL_INPUT_CAPACITY 128

struct shell_context {
  uint64_t hartid;
  uint64_t fdt_addr;
};

struct shell_command {
  const char *name;
  const char *help;
  void (*handler)(struct shell_context *ctx);
};

static void cmd_help(struct shell_context *ctx);
static void cmd_dmesg(struct shell_context *ctx);
static void cmd_halt(struct shell_context *ctx);
static void cmd_trapinfo(struct shell_context *ctx);
static void cmd_exptest(struct shell_context *ctx);
static void cmd_irqstat(struct shell_context *ctx);
static void cmd_ticks(struct shell_context *ctx);
static void cmd_raminfo(struct shell_context *ctx);
static void cmd_simplememtest(struct shell_context *ctx);
static void cmd_paging(struct shell_context *ctx);
static void cmd_heaptest(struct shell_context *ctx);
static void cmd_psmodel(struct shell_context *ctx);
static void cmd_ps(struct shell_context *ctx);
static void cmd_timerqueue(struct shell_context *ctx);
static void cmd_blkstat(struct shell_context *ctx);
static void cmd_fatinfo(struct shell_context *ctx);
static void cmd_mounts(struct shell_context *ctx);
static void cmd_tree(struct shell_context *ctx);
static void cmd_uappinfo(struct shell_context *ctx);
static void cmd_loadtest(struct shell_context *ctx);
static void cmd_devplan(struct shell_context *ctx);
static void cmd_netdev(struct shell_context *ctx);
static void cmd_netinfo(struct shell_context *ctx);
static void cmd_netstat(struct shell_context *ctx);
static void cmd_devdiag(struct shell_context *ctx);
static void cmd_netfuture(struct shell_context *ctx);

static const struct shell_command g_commands[] = {
    {"help", "show available kernel shell commands", cmd_help},
    {"dmesg", "show buffered boot/runtime log output", cmd_dmesg},
    {"halt", "request shutdown through OpenSBI system reset", cmd_halt},
    {"trapinfo", "show trap support and trap entry configuration", cmd_trapinfo},
    {"exptest", "trigger a controlled illegal instruction trap and print trap registers", cmd_exptest},
    {"irqstat", "show registered IRQ lines and controller summary", cmd_irqstat},
    {"ticks", "show timer tick count and recent clock event summary", cmd_ticks},
    {"raminfo", "show DTB-derived RAM bounds and page allocator region", cmd_raminfo},
    {"simplememtest", "allocate 4 pages then free them in reverse order", cmd_simplememtest},
    {"paging", "show satp, Sv39 mode, layout summary, and paging state", cmd_paging},
    {"heaptest", "exercise kmalloc/kfree on the formal paged kernel heap", cmd_heaptest},
    {"psmodel", "show the process/user-shell execution model summary", cmd_psmodel},
    {"ps", "show idle, kernel, and user execution entities", cmd_ps},
    {"timerqueue", "show current timer-wait queue entries and remaining wait time", cmd_timerqueue},
    {"blkstat", "show virtio-blk init status, fixed 64 MiB disk, and storage layering summary", cmd_blkstat},
    {"fatinfo", "show FAT32 BPB fields, root summary, required dirs, and mount status", cmd_fatinfo},
    {"mounts", "show active VFS mount point, fs type, and root vnode summary", cmd_mounts},
    {"tree", "show the root VFS tree and the preloaded image files/directories", cmd_tree},
    {"uappinfo", "show the embedded default user ELF summary", cmd_uappinfo},
    {"loadtest", "load /bin/pcdemo.elf from the filesystem and run the producer-consumer demo", cmd_loadtest},
    {"devplan", "show device layering, registry design, and module responsibility summary", cmd_devplan},
    {"netdev", "show the registered virtio-net device object summary", cmd_netdev},
    {"netinfo", "show MAC address, queue configuration, and virtio-net init summary", cmd_netinfo},
    {"netstat", "show packet counters, error counters, and recent network interrupt summary", cmd_netstat},
    {"devdiag", "show unified device and network diagnostic summary", cmd_devdiag},
    {"netfuture", "show future device/network abstraction and expansion plan", cmd_netfuture},
};

static void shell_prompt(void) {
  console_write("MyVibeOS> ");
}

static void cmd_help(struct shell_context *ctx) {
  size_t i;
  (void)ctx;
  for (i = 0; i < sizeof(g_commands) / sizeof(g_commands[0]); ++i) {
    log_printf("%s - %s\n", g_commands[i].name, g_commands[i].help);
  }
}

static void cmd_dmesg(struct shell_context *ctx) {
  (void)ctx;
  console_write("---- kernel log begin ----\n");
  console_write(log_buffer_data());
  if (log_buffer_size() == 0) {
    console_write("(log buffer is empty)\n");
  } else if (log_buffer_data()[log_buffer_size() - 1] != '\n') {
    console_write("\n");
  }
  console_write("---- kernel log end ----\n");
}

static void cmd_halt(struct shell_context *ctx) {
  (void)ctx;
  log_printf("halt requested: shutting down QEMU via OpenSBI\n");
  sbi_shutdown();
}

static void cmd_trapinfo(struct shell_context *ctx) {
  (void)ctx;
  trap_print_info();
}

static void cmd_exptest(struct shell_context *ctx) {
  (void)ctx;
  log_printf("exptest: triggering a controlled illegal instruction trap\n");
  if (trap_run_exception_test()) {
    trap_print_last();
  } else {
    log_printf("exptest: no trap snapshot was recorded\n");
  }
}

static void cmd_irqstat(struct shell_context *ctx) {
  (void)ctx;
  irq_print_status();
}

static void cmd_ticks(struct shell_context *ctx) {
  (void)ctx;
  clock_print_status();
}

static void cmd_raminfo(struct shell_context *ctx) {
  (void)ctx;
  mm_print_ram_info();
}

static void cmd_simplememtest(struct shell_context *ctx) {
  (void)ctx;
  mm_run_simple_memtest();
}

static void cmd_paging(struct shell_context *ctx) {
  (void)ctx;
  paging_print_status();
}

static void cmd_heaptest(struct shell_context *ctx) {
  (void)ctx;
  heap_run_test();
}

static void cmd_psmodel(struct shell_context *ctx) {
  (void)ctx;
  proc_print_model();
}

static void cmd_ps(struct shell_context *ctx) {
  (void)ctx;
  proc_print_ps();
}

static void cmd_timerqueue(struct shell_context *ctx) {
  (void)ctx;
  proc_print_timer_queue();
}

static void cmd_blkstat(struct shell_context *ctx) {
  (void)ctx;
  blk_print_status();
}

static void cmd_fatinfo(struct shell_context *ctx) {
  (void)ctx;
  fat_print_info();
}

static void cmd_mounts(struct shell_context *ctx) {
  (void)ctx;
  vfs_print_mounts();
}

static void cmd_tree(struct shell_context *ctx) {
  (void)ctx;
  vfs_print_tree();
}

static void cmd_uappinfo(struct shell_context *ctx) {
  (void)ctx;
  uapp_print_info();
}

static void cmd_loadtest(struct shell_context *ctx) {
  (void)ctx;
  proc_run_loadtest();
}

static void cmd_devplan(struct shell_context *ctx) {
  (void)ctx;
  devmgr_print_plan();
  devmgr_print_registry();
}

static void cmd_netdev(struct shell_context *ctx) {
  (void)ctx;
  net_print_info();
}

static void cmd_netinfo(struct shell_context *ctx) {
  (void)ctx;
  net_print_info();
}

static void cmd_netstat(struct shell_context *ctx) {
  (void)ctx;
  net_print_status();
}

static void cmd_devdiag(struct shell_context *ctx) {
  (void)ctx;
  devmgr_print_diag();
  net_print_diag();
}

static void cmd_netfuture(struct shell_context *ctx) {
  (void)ctx;
  devmgr_print_future();
  net_print_future();
}

static void execute_command(struct shell_context *ctx, const char *line) {
  size_t i;
  if (line[0] == '\0') {
    return;
  }
  for (i = 0; i < sizeof(g_commands) / sizeof(g_commands[0]); ++i) {
    if (strcmp(line, g_commands[i].name) == 0) {
      g_commands[i].handler(ctx);
      return;
    }
  }
  log_printf("unknown command: %s\n", line);
}

void shell_run(uint64_t hartid, uint64_t fdt_addr) {
  struct shell_context ctx = {.hartid = hartid, .fdt_addr = fdt_addr};
  char line[SHELL_INPUT_CAPACITY];
  size_t len = 0;

  log_printf("kernel shell ready: hartid=%lu fdt=0x%lx\n", ctx.hartid, ctx.fdt_addr);
  log_printf("type 'help' to list commands\n");
  shell_prompt();

  for (;;) {
    int ch = console_getc();
    if (ch < 0) {
      continue;
    }
    if (ch == '\r' || ch == '\n') {
      console_write("\n");
      line[len] = '\0';
      execute_command(&ctx, line);
      len = 0;
      shell_prompt();
      continue;
    }
    if ((ch == '\b' || ch == 127) && len > 0) {
      --len;
      console_write("\b \b");
      continue;
    }
    if (ch >= 32 && ch <= 126) {
      if (len + 1 < SHELL_INPUT_CAPACITY) {
        line[len++] = (char)ch;
        console_putc((char)ch);
      }
    }
  }
}
