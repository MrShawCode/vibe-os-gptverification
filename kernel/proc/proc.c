#include "console.h"
#include "csr.h"
#include "debug.h"
#include "error.h"
#include "heap.h"
#include "log.h"
#include "mm.h"
#include "paging.h"
#include "proc.h"
#include "string.h"
#include "uapp.h"

#define PROC_KERNEL_STACK_SIZE (16UL * 1024UL)
#define PROC_SYSCALL_WRITE 1UL
#define PROC_SYSCALL_EXIT  2UL
#define ELF_PF_X 1UL
#define ELF_PF_R 4UL

extern void proc_enter_user(struct trap_frame *user_frame,
                            struct trap_frame *kernel_resume_frame,
                            uint64_t kernel_trap_stack_top);

struct loadtest_result {
  uint64_t entry;
  uint64_t user_stack_top;
  uint64_t user_stack_limit;
  uint64_t load_base;
  uint64_t load_end;
  uint64_t bytes_written;
  int exit_code;
  int did_switch;
  int completed;
};

static struct process g_boot_proc;
static struct process g_user_proc;
static struct proc_model_info g_proc_model;
static struct process *g_current;
static struct trap_frame g_user_frame;
static struct trap_frame g_kernel_resume_frame;
static struct loadtest_result g_loadtest_result;
static int g_user_trap_active;

static void proc_copy_name(char *dst, const char *src) {
  size_t i;

  for (i = 0; i + 1 < PROC_MAX_NAME && src[i] != '\0'; ++i) {
    dst[i] = src[i];
  }
  dst[i] = '\0';
}

static const char *proc_state_name(enum proc_state state) {
  switch (state) {
    case PROC_UNUSED:
      return "unused";
    case PROC_EMBRYO:
      return "embryo";
    case PROC_READY:
      return "ready";
    case PROC_RUNNING:
      return "running";
    case PROC_BLOCKED:
      return "blocked";
    case PROC_ZOMBIE:
      return "zombie";
    default:
      return "unknown";
  }
}

static void proc_user_access_begin(void) {
  csr_set_sstatus_bits(SSTATUS_SUM);
}

static void proc_user_access_end(void) {
  csr_clear_sstatus_bits(SSTATUS_SUM);
}

static int proc_map_user_page(uint64_t va, uint64_t flags) {
  uint64_t page = page_alloc();
  int rc;

  if (page == 0) {
    return MYV_ESTATE;
  }

  rc = paging_map_kernel_page(va, page, flags | PAGING_PAGE_USER);
  if (rc == MYV_EEXIST) {
    (void)page_free(page);
    return MYV_EOK;
  }
  if (rc != MYV_EOK) {
    (void)page_free(page);
    return rc;
  }
  return MYV_EOK;
}

static int proc_map_user_range(uint64_t start, uint64_t end, uint64_t flags) {
  uint64_t va;
  uint64_t aligned_end = (end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

  for (va = start & ~(PAGE_SIZE - 1); va < aligned_end; va += PAGE_SIZE) {
    int rc = proc_map_user_page(va, flags);
    if (rc != MYV_EOK) {
      return rc;
    }
  }
  return MYV_EOK;
}

static uint64_t proc_elf_segment_flags(const struct elf64_phdr *phdr) {
  uint64_t flags = PAGING_PAGE_WRITE;

  if ((phdr->p_flags & ELF_PF_R) != 0) {
    flags |= PAGING_PAGE_READ;
  }
  if ((phdr->p_flags & ELF_PF_X) != 0) {
    flags |= PAGING_PAGE_EXEC;
  }
  return flags;
}

static int proc_validate_uapp(const struct uapp_blob *blob) {
  if (blob->size < sizeof(struct elf64_ehdr)) {
    return 0;
  }
  return blob->ehdr->e_ident[0] == 0x7f &&
         blob->ehdr->e_ident[1] == 'E' &&
         blob->ehdr->e_ident[2] == 'L' &&
         blob->ehdr->e_ident[3] == 'F';
}

static int proc_prepare_user_process(void) {
  const struct uapp_blob *blob = uapp_hello_blob();
  const struct elf64_ehdr *ehdr = blob->ehdr;
  const struct elf64_phdr *phdrs;
  uint64_t i;
  uint64_t load_lo = ~0UL;
  uint64_t load_hi = 0;
  uint64_t kernel_stack_base = g_user_proc.kernel_stack_base;

  if (!proc_validate_uapp(blob)) {
    return MYV_EINVAL;
  }
  if (ehdr->e_phoff + (uint64_t)ehdr->e_phnum * sizeof(struct elf64_phdr) > blob->size) {
    return MYV_EINVAL;
  }

  if (kernel_stack_base == 0) {
    void *kernel_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
    if (kernel_stack == 0) {
      return MYV_ESTATE;
    }
    kernel_stack_base = (uint64_t)(uintptr_t)kernel_stack;
  }

  memset(&g_user_proc, 0, sizeof(g_user_proc));
  memset(&g_user_frame, 0, sizeof(g_user_frame));
  memset(&g_kernel_resume_frame, 0, sizeof(g_kernel_resume_frame));
  memset(&g_loadtest_result, 0, sizeof(g_loadtest_result));

  g_user_proc.pid = g_proc_model.next_pid++;
  g_user_proc.state = PROC_READY;
  proc_copy_name(g_user_proc.name, "hello");
  g_user_proc.page_table_root = paging_get_info()->root_pt_pa;
  g_user_proc.kernel_stack_base = kernel_stack_base;
  g_user_proc.kernel_stack_top = g_user_proc.kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_user_proc.seed.kernel_sp_top = g_user_proc.kernel_stack_top;
  g_user_proc.image.user_stack_top = PROC_MODEL_USER_STACK_TOP;
  g_user_proc.image.user_stack_limit = PROC_MODEL_USER_STACK_TOP - PROC_MODEL_USER_STACK_SIZE;
  g_user_proc.image.load_base = PAGING_USER_LOAD_BASE;
  g_user_proc.image.has_user_image = 1;

  g_loadtest_result.entry = ehdr->e_entry;
  g_loadtest_result.user_stack_top = g_user_proc.image.user_stack_top;
  g_loadtest_result.user_stack_limit = g_user_proc.image.user_stack_limit;
  g_loadtest_result.load_base = ~0UL;

  phdrs = (const struct elf64_phdr *)(const void *)(blob->start + ehdr->e_phoff);
  for (i = 0; i < (uint64_t)ehdr->e_phnum; ++i) {
    const struct elf64_phdr *ph = &phdrs[i];
    uint64_t seg_start;
    uint64_t seg_end;
    int rc;

    if (ph->p_type != UAPP_ELF_PT_LOAD || ph->p_memsz == 0) {
      continue;
    }
    if (ph->p_offset + ph->p_filesz > blob->size) {
      return MYV_EINVAL;
    }

    seg_start = ph->p_vaddr;
    seg_end = ph->p_vaddr + ph->p_memsz;
    rc = proc_map_user_range(seg_start, seg_end, proc_elf_segment_flags(ph));
    if (rc != MYV_EOK) {
      return rc;
    }

    proc_user_access_begin();
    memset((void *)(uintptr_t)ph->p_vaddr, 0, (size_t)ph->p_memsz);
    memcpy((void *)(uintptr_t)ph->p_vaddr,
           (const void *)(uintptr_t)(blob->start + ph->p_offset),
           (size_t)ph->p_filesz);
    proc_user_access_end();

    if (seg_start < load_lo) {
      load_lo = seg_start;
    }
    if (seg_end > load_hi) {
      load_hi = seg_end;
    }
  }

  if (load_lo == ~0UL) {
    return MYV_EINVAL;
  }
  if (proc_map_user_range(g_user_proc.image.user_stack_limit,
                          g_user_proc.image.user_stack_top,
                          PAGING_PAGE_READ | PAGING_PAGE_WRITE) != MYV_EOK) {
    return MYV_ESTATE;
  }

  g_user_proc.image.load_base = load_lo;
  g_user_proc.image.image_bytes = load_hi - load_lo;
  g_user_proc.seed.entry_pc = ehdr->e_entry;
  g_user_proc.seed.user_sp_top = g_user_proc.image.user_stack_top;
  g_loadtest_result.load_base = load_lo;
  g_loadtest_result.load_end = load_hi;

  g_user_frame.gpr[2] = g_user_proc.image.user_stack_top;
  g_user_frame.gpr[10] = 0;
  g_user_frame.gpr[11] = 0;
  g_user_frame.sepc = ehdr->e_entry;
  g_user_frame.sstatus = (csr_read_sstatus() | SSTATUS_SPIE) & ~SSTATUS_SPP;

  return MYV_EOK;
}

void proc_init(void) {
  void *kernel_stack;

  memset(&g_boot_proc, 0, sizeof(g_boot_proc));
  memset(&g_user_proc, 0, sizeof(g_user_proc));
  memset(&g_proc_model, 0, sizeof(g_proc_model));
  memset(&g_loadtest_result, 0, sizeof(g_loadtest_result));

  kernel_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  if (kernel_stack == 0) {
    log_printf("proc init: kernel stack allocation failed, keeping null stack seed\n");
  }

  g_boot_proc.pid = PROC_PID_MIN;
  g_boot_proc.state = PROC_RUNNING;
  proc_copy_name(g_boot_proc.name, "kinit");
  g_boot_proc.page_table_root = paging_get_info()->root_pt_pa;
  g_boot_proc.kernel_stack_base = (uint64_t)(uintptr_t)kernel_stack;
  g_boot_proc.kernel_stack_top = g_boot_proc.kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_boot_proc.seed.entry_pc = 0;
  g_boot_proc.seed.kernel_sp_top = g_boot_proc.kernel_stack_top;
  g_boot_proc.seed.user_sp_top = PROC_MODEL_USER_STACK_TOP;
  g_boot_proc.image.load_base = PAGING_USER_LOAD_BASE;
  g_boot_proc.image.image_bytes = 0;
  g_boot_proc.image.user_stack_top = PROC_MODEL_USER_STACK_TOP;
  g_boot_proc.image.user_stack_limit = PROC_MODEL_USER_STACK_TOP - PROC_MODEL_USER_STACK_SIZE;
  g_boot_proc.image.has_user_image = 0;

  g_current = &g_boot_proc;
  g_proc_model.next_pid = PROC_PID_MIN + 1;
  g_proc_model.current_pid = g_boot_proc.pid;
  g_proc_model.init_pid = g_boot_proc.pid;
  g_proc_model.current_state = g_boot_proc.state;
  g_proc_model.has_real_user_process = 0;
  g_user_trap_active = 0;

  log_printf("proc init: bootstrap task pid=%lu name=%s model=single-address-space placeholder user-image=%s\n",
             g_boot_proc.pid, g_boot_proc.name,
             g_boot_proc.image.has_user_image ? "yes" : "no");
}

void proc_print_model(void) {
  log_printf("process model:\n");
  log_printf("  pcb fields: pid state name seed{pc,ksp,usp} image{load,size,ustack} satp_root kstack flags\n");
  log_printf("  states: unused -> embryo -> ready -> running -> blocked -> zombie\n");
  log_printf("  pid allocation: monotonic from %lu, reserved bootstrap pid=%lu, no recycle in this teaching stage\n",
             (uint64_t)PROC_PID_MIN, g_proc_model.init_pid);
  log_printf("  address-space model: one shared kernel address space today, per-process page table root kept as future hook\n");
  log_printf("  kernel stack: dedicated per-process kernel stack, current bootstrap stack=[0x%lx,0x%lx)\n",
             g_boot_proc.kernel_stack_base, g_boot_proc.kernel_stack_top);
  log_printf("  user stack convention: reserved future user stack top=0x%lx limit=0x%lx\n",
             g_boot_proc.image.user_stack_top, g_boot_proc.image.user_stack_limit);
  log_printf("  program image convention: future user image load base=0x%lx, size tracked in PCB image descriptor\n",
             g_boot_proc.image.load_base);
  log_printf("  current execution entity: pid=%lu name=%s state=%s\n",
             g_boot_proc.pid, g_boot_proc.name, proc_state_name(g_boot_proc.state));
  log_printf("  runtime note: loadtest can instantiate one transient embedded user task and return to kernel\n");
  log_printf("  deferred capabilities: no fork/exec/wait, no user-mode isolation, no scheduler queue yet\n");
  log_printf("  extension path: later context switch saves/restores PCB seed, loader fills image descriptor, scheduler moves state\n");
}

int proc_run_loadtest(void) {
  int rc = proc_prepare_user_process();

  if (rc != MYV_EOK) {
    log_printf("loadtest: loader preparation failed rc=%lu\n", (uint64_t)rc);
    return rc;
  }

  g_user_proc.state = PROC_RUNNING;
  g_current = &g_user_proc;
  g_proc_model.current_pid = g_user_proc.pid;
  g_proc_model.current_state = g_user_proc.state;
  g_proc_model.has_real_user_process = 1;
  g_user_trap_active = 1;

  log_printf("loadtest: embedded loader found hello ELF and built a minimal user context\n");
  log_printf("loadtest: entry=0x%lx user_stack=[0x%lx,0x%lx) load_range=[0x%lx,0x%lx)\n",
             g_loadtest_result.entry,
             g_loadtest_result.user_stack_limit,
             g_loadtest_result.user_stack_top,
             g_loadtest_result.load_base,
             g_loadtest_result.load_end);
  log_printf("loadtest: switching kernel -> user now\n");

  proc_enter_user(&g_user_frame, &g_kernel_resume_frame, g_user_proc.kernel_stack_top);

  g_user_trap_active = 0;
  g_current = &g_boot_proc;
  g_boot_proc.state = PROC_RUNNING;
  g_proc_model.current_pid = g_boot_proc.pid;
  g_proc_model.current_state = g_boot_proc.state;
  g_user_proc.state = PROC_ZOMBIE;

  log_printf("loadtest: returned to kernel exit_code=%lu bytes_written=%lu switched=%s\n",
             (uint64_t)g_loadtest_result.exit_code,
             g_loadtest_result.bytes_written,
             g_loadtest_result.did_switch ? "yes" : "no");
  log_printf("loadtest: this loader path uses embedded kernel data only; later filesystem stages will replace that source\n");
  return MYV_EOK;
}

int proc_handle_user_trap(struct trap_frame *frame) {
  uint64_t syscall_nr;

  if (!g_user_trap_active) {
    return 0;
  }
  if (frame->scause != 8UL) {
    return 0;
  }

  syscall_nr = frame->gpr[17];
  if (syscall_nr == PROC_SYSCALL_WRITE) {
    uint64_t fd = frame->gpr[10];
    const char *buf = (const char *)(uintptr_t)frame->gpr[11];
    uint64_t len = frame->gpr[12];
    uint64_t i;

    frame->sepc += 4;
    if (fd != 1) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }

    proc_user_access_begin();
    for (i = 0; i < len; ++i) {
      console_putc(buf[i]);
    }
    proc_user_access_end();
    g_loadtest_result.bytes_written += len;
    frame->gpr[10] = len;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_EXIT) {
    g_loadtest_result.exit_code = (int)frame->gpr[10];
    g_loadtest_result.completed = 1;
    g_loadtest_result.did_switch = 1;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  frame->sepc += 4;
  frame->gpr[10] = (uint64_t)-1;
  return 1;
}

const struct process *proc_current(void) {
  return g_current;
}

const struct proc_model_info *proc_model_info(void) {
  return &g_proc_model;
}