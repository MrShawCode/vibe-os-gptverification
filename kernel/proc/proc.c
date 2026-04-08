#include "console.h"
#include "csr.h"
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
#define PROC_SYSCALL_YIELD 3UL
#define PROC_SYSCALL_SLEEP 4UL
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
  uint64_t yield_count;
  uint64_t timeslice_count;
  uint64_t scheduler_passes;
  uint64_t sleep_count;
  uint64_t wake_count;
  int exit_code;
  int did_switch;
  int completed;
};

struct timer_wait_entry {
  struct process *proc;
  uint64_t wake_tick;
  const char *reason;
  int active;
};

enum proc_run_event {
  PROC_RUN_NONE = 0,
  PROC_RUN_YIELDED,
  PROC_RUN_TIMESLICE,
  PROC_RUN_BLOCKED,
  PROC_RUN_EXITED
};

static struct process g_idle_proc;
static struct process g_boot_proc;
static struct process g_user_proc;
static struct proc_model_info g_proc_model;
static struct process *g_current;
static struct trap_frame g_user_frame;
static struct trap_frame g_kernel_resume_frame;
static struct loadtest_result g_loadtest_result;
static struct timer_wait_entry g_timer_wait;
static enum proc_run_event g_run_event;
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

static const char *proc_role_name(const struct process *proc) {
  if ((proc->flags & PROC_FLAG_IDLE) != 0) {
    return "idle";
  }
  if ((proc->flags & PROC_FLAG_USER) != 0) {
    return "user";
  }
  return "kernel";
}

static void proc_state_transition(struct process *proc, enum proc_state next, const char *reason) {
  enum proc_state prev = proc->state;

  if (prev == next) {
    return;
  }

  proc->state = next;
  log_printf("proc state: pid=%lu name=%s %s -> %s reason=%s\n",
             proc->pid,
             proc->name,
             proc_state_name(prev),
             proc_state_name(next),
             reason);
}

static void proc_set_current(struct process *proc, enum proc_state state) {
  g_current = proc;
  proc->state = state;
  g_proc_model.current_pid = proc->pid;
  g_proc_model.current_state = proc->state;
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

static void proc_print_one(const struct process *proc) {
  log_printf("  pid=%lu role=%s name=%s state=%s flags=0x%lx satp_root=0x%lx\n",
             proc->pid,
             proc_role_name(proc),
             proc->name[0] != '\0' ? proc->name : "(empty)",
             proc_state_name(proc->state),
             proc->flags,
             proc->page_table_root);
}

static void proc_timer_queue_insert(struct process *proc, uint64_t sleep_ticks, const char *reason) {
  uint64_t now = clock_tick_count();

  g_timer_wait.proc = proc;
  g_timer_wait.wake_tick = now + sleep_ticks;
  g_timer_wait.reason = reason;
  g_timer_wait.active = 1;
}

static void proc_timer_queue_wake_ready(void) {
  if (!g_timer_wait.active) {
    return;
  }
  if (clock_tick_count() < g_timer_wait.wake_tick) {
    return;
  }

  g_timer_wait.active = 0;
  g_loadtest_result.wake_count += 1;
  proc_state_transition(g_timer_wait.proc, PROC_READY, "timer wakeup reached");
}

static int proc_prepare_user_process(void) {
  const struct uapp_blob *blob = uapp_default_blob();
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
  memset(&g_timer_wait, 0, sizeof(g_timer_wait));

  g_user_proc.pid = g_proc_model.next_pid++;
  g_user_proc.state = PROC_READY;
  proc_copy_name(g_user_proc.name, uapp_default_name());
  g_user_proc.page_table_root = paging_get_info()->root_pt_pa;
  g_user_proc.kernel_stack_base = kernel_stack_base;
  g_user_proc.kernel_stack_top = g_user_proc.kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_user_proc.seed.kernel_sp_top = g_user_proc.kernel_stack_top;
  g_user_proc.image.user_stack_top = PROC_MODEL_USER_STACK_TOP;
  g_user_proc.image.user_stack_limit = PROC_MODEL_USER_STACK_TOP - PROC_MODEL_USER_STACK_SIZE;
  g_user_proc.image.load_base = PAGING_USER_LOAD_BASE;
  g_user_proc.image.has_user_image = 1;
  g_user_proc.flags = PROC_FLAG_USER;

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

  g_proc_model.has_real_user_process = 1;
  g_run_event = PROC_RUN_NONE;
  return MYV_EOK;
}

void proc_init(void) {
  void *idle_stack;
  void *kernel_stack;

  memset(&g_idle_proc, 0, sizeof(g_idle_proc));
  memset(&g_boot_proc, 0, sizeof(g_boot_proc));
  memset(&g_user_proc, 0, sizeof(g_user_proc));
  memset(&g_proc_model, 0, sizeof(g_proc_model));
  memset(&g_loadtest_result, 0, sizeof(g_loadtest_result));
  memset(&g_timer_wait, 0, sizeof(g_timer_wait));

  idle_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  kernel_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  if (idle_stack == 0 || kernel_stack == 0) {
    log_printf("proc init: kernel stack allocation failed, keeping null stack seed\n");
  }

  g_idle_proc.pid = PROC_PID_IDLE;
  g_idle_proc.state = PROC_READY;
  proc_copy_name(g_idle_proc.name, "idle");
  g_idle_proc.page_table_root = paging_get_info()->root_pt_pa;
  g_idle_proc.kernel_stack_base = (uint64_t)(uintptr_t)idle_stack;
  g_idle_proc.kernel_stack_top = g_idle_proc.kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_idle_proc.seed.kernel_sp_top = g_idle_proc.kernel_stack_top;
  g_idle_proc.flags = PROC_FLAG_IDLE | PROC_FLAG_KERNEL;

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
  g_boot_proc.flags = PROC_FLAG_KERNEL;

  proc_set_current(&g_boot_proc, PROC_RUNNING);
  g_proc_model.next_pid = PROC_PID_MIN + 1;
  g_proc_model.current_pid = g_boot_proc.pid;
  g_proc_model.init_pid = g_boot_proc.pid;
  g_proc_model.idle_pid = g_idle_proc.pid;
  g_proc_model.current_state = g_boot_proc.state;
  g_proc_model.has_real_user_process = 0;
  g_user_trap_active = 0;
  g_run_event = PROC_RUN_NONE;

  log_printf("proc init: bootstrap pid=%lu name=%s idle pid=%lu shared-kernel-aspace=yes rr_slice=%lu time-units (~100ms)\n",
             g_boot_proc.pid,
             g_boot_proc.name,
             g_idle_proc.pid,
             (uint64_t)PROC_SCHED_TIMESLICE_TIME_UNITS);
}

void proc_print_model(void) {
  log_printf("process model:\n");
  log_printf("  scheduler: timer-driven round-robin plus blocking/wakeup support\n");
  log_printf("  sleep API: USER_SYS_SLEEP waits in tick units, %lu ticks ~= 1 second\n",
             (uint64_t)PROC_SLEEP_TICKS_PER_SECOND);
  log_printf("  timer queue: one minimal wait entry today, intended as the future base for sleep, I/O wait, and sync events\n");
  log_printf("  trap context safe work: account tick, inspect timer wait, mark task ready, request reschedule\n");
  log_printf("  deferred work: richer queues, multi-process fairness, and non-timer wake sources\n");
  log_printf("  loadtest default target: %s via the existing chapter-4 embedded ELF loader path\n",
             uapp_default_name());
  log_printf("  current execution entity: pid=%lu name=%s state=%s\n",
             g_current->pid, g_current->name, proc_state_name(g_current->state));
}

void proc_print_ps(void) {
  log_printf("process table:\n");
  proc_print_one(&g_idle_proc);
  proc_print_one(&g_boot_proc);
  if (g_user_proc.pid != 0 || (g_user_proc.flags & PROC_FLAG_USER) != 0) {
    proc_print_one(&g_user_proc);
  } else {
    log_printf("  pid=- role=user name=%s state=%s flags=0x0 satp_root=0x0\n",
               uapp_default_name(), "not-loaded");
  }
  log_printf("  current pid=%lu next_pid=%lu loader_default=%s\n",
             g_proc_model.current_pid, g_proc_model.next_pid, uapp_default_name());
}

void proc_print_timer_queue(void) {
  log_printf("timer queue:\n");
  if (!g_timer_wait.active || g_timer_wait.proc == 0) {
    log_printf("  empty\n");
    return;
  }

  if (clock_tick_count() >= g_timer_wait.wake_tick) {
    log_printf("  pid=%lu name=%s state=%s remaining_ticks=0 wake_tick=%lu reason=%s\n",
               g_timer_wait.proc->pid,
               g_timer_wait.proc->name,
               proc_state_name(g_timer_wait.proc->state),
               g_timer_wait.wake_tick,
               g_timer_wait.reason);
    return;
  }

  log_printf("  pid=%lu name=%s state=%s remaining_ticks=%lu wake_tick=%lu reason=%s\n",
             g_timer_wait.proc->pid,
             g_timer_wait.proc->name,
             proc_state_name(g_timer_wait.proc->state),
             g_timer_wait.wake_tick - clock_tick_count(),
             g_timer_wait.wake_tick,
             g_timer_wait.reason);
}

int proc_run_loadtest(void) {
  int rc = proc_prepare_user_process();
  int idle_announced = 0;

  if (rc != MYV_EOK) {
    log_printf("loadtest: loader preparation failed rc=%lu\n", (uint64_t)rc);
    return rc;
  }

  g_boot_proc.state = PROC_BLOCKED;
  g_user_trap_active = 1;

  log_printf("loadtest: embedded loader reused for default target %s\n", uapp_default_name());
  log_printf("loadtest: entry=0x%lx user_stack=[0x%lx,0x%lx) load_range=[0x%lx,0x%lx)\n",
             g_loadtest_result.entry,
             g_loadtest_result.user_stack_limit,
             g_loadtest_result.user_stack_top,
             g_loadtest_result.load_base,
             g_loadtest_result.load_end);
  log_printf("loadtest: blocking, wakeup, and timer queue support are active\n");
  log_printf("loadtest: initial scheduler snapshot before first user switch\n");
  proc_print_ps();

  while (!g_loadtest_result.completed) {
    proc_timer_queue_wake_ready();

    if (g_user_proc.state == PROC_READY) {
      if (g_idle_proc.state == PROC_RUNNING) {
        proc_state_transition(&g_idle_proc, PROC_READY, "ordinary task became runnable again");
      }
      proc_state_transition(&g_user_proc, PROC_RUNNING, "scheduler dispatched runnable user task");
      idle_announced = 0;
      proc_set_current(&g_user_proc, PROC_RUNNING);
      g_run_event = PROC_RUN_NONE;
      ++g_loadtest_result.scheduler_passes;
      proc_enter_user(&g_user_frame, &g_kernel_resume_frame, g_user_proc.kernel_stack_top);

      if (g_run_event == PROC_RUN_EXITED) {
        break;
      }
      continue;
    }

    if (g_user_proc.state == PROC_BLOCKED) {
      if (!idle_announced) {
        proc_state_transition(&g_idle_proc, PROC_RUNNING, "no ordinary runnable task; entering idle wait");
        idle_announced = 1;
      }
      proc_set_current(&g_idle_proc, PROC_RUNNING);
      ++g_loadtest_result.scheduler_passes;
      csr_set_sstatus_bits(SSTATUS_SIE);
      __asm__ volatile("wfi");
      continue;
    }

    if (g_user_proc.state == PROC_ZOMBIE) {
      break;
    }

    log_printf("loadtest: unexpected scheduler state user=%s\n", proc_state_name(g_user_proc.state));
    break;
  }

  g_user_trap_active = 0;
  if (g_idle_proc.state == PROC_RUNNING) {
    proc_state_transition(&g_idle_proc, PROC_READY, "loadtest completed and idle wait ended");
  }
  proc_set_current(&g_boot_proc, PROC_RUNNING);
  if (!g_loadtest_result.completed) {
    proc_state_transition(&g_user_proc, PROC_BLOCKED, "loadtest ended unexpectedly before user exit");
  }

  log_printf("loadtest: returned to kernel exit_code=%lu bytes_written=%lu sleeps=%lu wakes=%lu yields=%lu timeslices=%lu schedules=%lu switched=%s\n",
             (uint64_t)g_loadtest_result.exit_code,
             g_loadtest_result.bytes_written,
             g_loadtest_result.sleep_count,
             g_loadtest_result.wake_count,
             g_loadtest_result.yield_count,
             g_loadtest_result.timeslice_count,
             g_loadtest_result.scheduler_passes,
             g_loadtest_result.did_switch ? "yes" : "no");
  log_printf("loadtest: final scheduler snapshot after user completion\n");
  proc_print_ps();
  return MYV_EOK;
}

int proc_handle_timer_interrupt(struct trap_frame *frame) {
  proc_timer_queue_wake_ready();

  if (!g_user_trap_active) {
    return 0;
  }
  if (g_current != &g_user_proc) {
    return 0;
  }
  if ((frame->sstatus & SSTATUS_SPP) != 0) {
    return 0;
  }

  g_user_frame = *frame;
  g_user_proc.state = PROC_READY;
  g_loadtest_result.timeslice_count += 1;
  g_loadtest_result.did_switch = 1;
  g_run_event = PROC_RUN_TIMESLICE;
  *frame = g_kernel_resume_frame;
  return 1;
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

  if (syscall_nr == PROC_SYSCALL_YIELD) {
    frame->sepc += 4;
    frame->gpr[10] = 0;
    g_user_frame = *frame;
    g_user_proc.state = PROC_READY;
    g_loadtest_result.yield_count += 1;
    g_loadtest_result.did_switch = 1;
    g_run_event = PROC_RUN_YIELDED;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_SLEEP) {
    uint64_t sleep_ticks = frame->gpr[10];

    frame->sepc += 4;
    frame->gpr[10] = 0;
    if (sleep_ticks == 0) {
      return 1;
    }

    g_user_frame = *frame;
    proc_timer_queue_insert(&g_user_proc, sleep_ticks, "sleep syscall");
    proc_state_transition(&g_user_proc, PROC_BLOCKED, "sleep waiting on timer queue");
    g_loadtest_result.sleep_count += 1;
    g_loadtest_result.did_switch = 1;
    g_run_event = PROC_RUN_BLOCKED;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_EXIT) {
    frame->sepc += 4;
    g_loadtest_result.exit_code = (int)frame->gpr[10];
    g_loadtest_result.completed = 1;
    g_loadtest_result.did_switch = 1;
    proc_state_transition(&g_user_proc, PROC_ZOMBIE, "user exit completed");
    g_run_event = PROC_RUN_EXITED;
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
