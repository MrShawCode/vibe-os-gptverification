
#include "console.h"
#include "csr.h"
#include "debug.h"
#include "device.h"
#include "error.h"
#include "fat32.h"
#include "heap.h"
#include "log.h"
#include "mm.h"
#include "net.h"
#include "paging.h"
#include "proc.h"
#include "sbi.h"
#include "string.h"
#include "uapp.h"
#include "vfs.h"

#define PROC_KERNEL_STACK_SIZE (16UL * 1024UL)
#define PROC_PATH_CAP 32
#define PROC_READ_CAP (32UL * 1024UL)

#define PROC_SYSCALL_WRITE 1UL
#define PROC_SYSCALL_EXIT  2UL
#define PROC_SYSCALL_YIELD 3UL
#define PROC_SYSCALL_SLEEP 4UL
#define PROC_SYSCALL_FORK  5UL
#define PROC_SYSCALL_SEM_INIT 6UL
#define PROC_SYSCALL_SEM_WAIT 7UL
#define PROC_SYSCALL_SEM_POST 8UL
#define PROC_SYSCALL_PC_PRODUCE_RESERVE 9UL
#define PROC_SYSCALL_PC_BUFFER_PUT 10UL
#define PROC_SYSCALL_PC_BUFFER_GET 11UL
#define PROC_SYSCALL_PC_CONSUME_COMMIT 12UL
#define PROC_SYSCALL_PC_SHOULD_STOP 13UL
#define PROC_SYSCALL_PC_CLAIM_ROLE 14UL
#define PROC_SYSCALL_GETC 15UL
#define PROC_SYSCALL_LS 16UL
#define PROC_SYSCALL_CAT 17UL
#define PROC_SYSCALL_RUN 18UL
#define PROC_SYSCALL_FSCK 19UL
#define PROC_SYSCALL_SHUTDOWN 20UL
#define PROC_SYSCALL_DEVPLAN 21UL
#define PROC_SYSCALL_NETDEV 22UL
#define PROC_SYSCALL_NETINFO 23UL
#define PROC_SYSCALL_NETSTAT 24UL
#define PROC_SYSCALL_IPCONFIG 25UL
#define PROC_SYSCALL_PING 26UL
#define PROC_SYSCALL_DEVDIAG 27UL
#define PROC_SYSCALL_NETFUTURE 28UL

#define ELF_PF_X 1UL
#define ELF_PF_R 4UL
#define PROC_WAIT_NONE 0UL
#define PROC_WAIT_SLEEP 1UL
#define PROC_WAIT_SEM_BASE 0x100UL

extern void proc_enter_user(struct trap_frame *user_frame,
                            struct trap_frame *kernel_resume_frame,
                            uint64_t kernel_trap_stack_top);

struct timer_wait_entry {
  struct process *proc;
  uint64_t wake_tick;
  int active;
};

struct kernel_semaphore {
  int initialized;
  int value;
  int waiters[PROC_MAX_USER_TASKS];
  int waiter_count;
};

struct pc_runtime {
  int next_role_claim;
  int buffer_full;
  int buffer_item;
  int shutdown;
  int total_target;
  int next_item;
  int consumed_total;
  int producer_count;
  int consumer_count;
};

struct user_slot {
  struct process proc;
  struct trap_frame frame;
  int used;
  int slot_id;
  uint64_t wait_reason;
};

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
  uint64_t fork_count;
  uint64_t semaphore_waits;
  uint64_t semaphore_wakes;
  int exit_code;
  int did_switch;
  int completed;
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
static struct proc_model_info g_proc_model;
static struct process *g_current;
static struct trap_frame g_kernel_resume_frame;
static struct timer_wait_entry g_timer_wait[PROC_MAX_USER_TASKS];
static struct kernel_semaphore g_sems[PROC_MAX_SEMAPHORES];
static struct user_slot g_users[PROC_MAX_USER_TASKS];
static struct pc_runtime g_pc_runtime;
static struct loadtest_result g_loadtest_result;
static enum proc_run_event g_run_event;
static int g_user_trap_active;
static int g_current_slot;
static int g_rr_cursor;
static int g_user_shell_session;
static char g_pending_user_path[PROC_PATH_CAP];
static int g_have_pending_user_path;

static void proc_copy_name(char *dst, const char *src) {
  size_t i;
  for (i = 0; i + 1 < PROC_MAX_NAME && src[i] != '\0'; ++i) {
    dst[i] = src[i];
  }
  dst[i] = '\0';
}

static void proc_copy_path(char *dst, size_t cap, const char *src) {
  size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  if (cap != 0) {
    dst[i] = '\0';
  }
}

static const char *proc_basename(const char *path) {
  const char *name = path;
  while (*path != '\0') {
    if (*path == '/') {
      name = path + 1;
    }
    ++path;
  }
  return *name == '\0' ? "/" : name;
}

static const char *proc_state_name(enum proc_state state) {
  switch (state) {
    case PROC_UNUSED: return "unused";
    case PROC_EMBRYO: return "embryo";
    case PROC_READY: return "ready";
    case PROC_RUNNING: return "running";
    case PROC_BLOCKED: return "blocked";
    case PROC_ZOMBIE: return "zombie";
    default: return "unknown";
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

static int proc_validate_elf(const uint8_t *data, uint64_t size) {
  const struct elf64_ehdr *ehdr = (const struct elf64_ehdr *)(const void *)data;

  if (size < sizeof(struct elf64_ehdr)) {
    return 0;
  }
  return ehdr->e_ident[0] == 0x7f &&
         ehdr->e_ident[1] == 'E' &&
         ehdr->e_ident[2] == 'L' &&
         ehdr->e_ident[3] == 'F';
}

static uint64_t proc_stack_top_for_slot(int slot) {
  return PROC_MODEL_USER_STACK_TOP - (uint64_t)slot * PROC_MODEL_USER_STACK_SIZE;
}

static uint64_t proc_stack_limit_for_slot(int slot) {
  return proc_stack_top_for_slot(slot) - PROC_MODEL_USER_STACK_SIZE;
}

static int proc_alloc_slot(void) {
  int i;
  for (i = 0; i < PROC_MAX_USER_TASKS; ++i) {
    if (!g_users[i].used) {
      g_users[i].used = 1;
      g_users[i].slot_id = i;
      g_users[i].wait_reason = PROC_WAIT_NONE;
      memset(&g_users[i].frame, 0, sizeof(g_users[i].frame));
      memset(&g_users[i].proc, 0, sizeof(g_users[i].proc));
      return i;
    }
  }
  return -1;
}

static void proc_reset_user_world(void) {
  memset(&g_loadtest_result, 0, sizeof(g_loadtest_result));
  memset(&g_pc_runtime, 0, sizeof(g_pc_runtime));
  memset(g_users, 0, sizeof(g_users));
  memset(g_timer_wait, 0, sizeof(g_timer_wait));
  memset(g_sems, 0, sizeof(g_sems));
  g_current_slot = -1;
  g_rr_cursor = 0;
}
static int proc_any_user_alive(void) {
  int i;
  for (i = 0; i < PROC_MAX_USER_TASKS; ++i) {
    if (g_users[i].used && g_users[i].proc.state != PROC_ZOMBIE) {
      return 1;
    }
  }
  return 0;
}

static int proc_find_next_ready_slot(void) {
  int step;
  for (step = 1; step <= PROC_MAX_USER_TASKS; ++step) {
    int idx = (g_rr_cursor + step) % PROC_MAX_USER_TASKS;
    if (g_users[idx].used && g_users[idx].proc.state == PROC_READY) {
      g_rr_cursor = idx;
      return idx;
    }
  }
  return -1;
}

static void proc_timer_queue_insert(int slot, uint64_t sleep_ticks) {
  g_timer_wait[slot].proc = &g_users[slot].proc;
  g_timer_wait[slot].wake_tick = clock_tick_count() + sleep_ticks;
  g_timer_wait[slot].active = 1;
}

static void proc_timer_queue_wake_ready(void) {
  int i;
  for (i = 0; i < PROC_MAX_USER_TASKS; ++i) {
    if (!g_timer_wait[i].active) {
      continue;
    }
    if (clock_tick_count() < g_timer_wait[i].wake_tick) {
      continue;
    }
    g_timer_wait[i].active = 0;
    if (g_users[i].used && g_users[i].proc.state == PROC_BLOCKED && g_users[i].wait_reason == PROC_WAIT_SLEEP) {
      g_users[i].wait_reason = PROC_WAIT_NONE;
      g_users[i].proc.state = PROC_READY;
      g_loadtest_result.wake_count += 1;
    }
  }
}

static void proc_sem_wake_one(int sem_id) {
  struct kernel_semaphore *sem = &g_sems[sem_id];
  int slot;
  int i;

  if (sem->waiter_count == 0) {
    sem->value += 1;
    return;
  }

  slot = sem->waiters[0];
  for (i = 1; i < sem->waiter_count; ++i) {
    sem->waiters[i - 1] = sem->waiters[i];
  }
  sem->waiter_count -= 1;
  if (slot >= 0 && slot < PROC_MAX_USER_TASKS && g_users[slot].used) {
    g_users[slot].wait_reason = PROC_WAIT_NONE;
    g_users[slot].proc.state = PROC_READY;
    g_loadtest_result.semaphore_wakes += 1;
  }
}

static void proc_pc_shutdown_release(void) {
  while (g_sems[0].waiter_count > 0) {
    proc_sem_wake_one(0);
  }
  while (g_sems[1].waiter_count > 0) {
    proc_sem_wake_one(1);
  }
  while (g_sems[2].waiter_count > 0) {
    proc_sem_wake_one(2);
  }
}

static void proc_copy_and_relocate_stack(int parent_slot, int child_slot, struct trap_frame *child_frame) {
  uint64_t parent_lo = g_users[parent_slot].proc.image.user_stack_limit;
  uint64_t parent_hi = g_users[parent_slot].proc.image.user_stack_top;
  uint64_t child_lo = g_users[child_slot].proc.image.user_stack_limit;
  uint64_t delta = child_lo - parent_lo;
  uint64_t *src = (uint64_t *)(uintptr_t)parent_lo;
  uint64_t *dst = (uint64_t *)(uintptr_t)child_lo;
  size_t words = (size_t)(PROC_MODEL_USER_STACK_SIZE / sizeof(uint64_t));
  size_t i;
  int reg;

  proc_user_access_begin();
  memcpy((void *)(uintptr_t)child_lo, (const void *)(uintptr_t)parent_lo, (size_t)PROC_MODEL_USER_STACK_SIZE);
  for (i = 0; i < words; ++i) {
    uint64_t value = src[i];
    if (value >= parent_lo && value < parent_hi) {
      dst[i] = value + delta;
    }
  }
  proc_user_access_end();

  for (reg = 0; reg < 32; ++reg) {
    uint64_t value = child_frame->gpr[reg];
    if (value >= parent_lo && value < parent_hi) {
      child_frame->gpr[reg] = value + delta;
    }
  }
}

static int proc_copy_user_string(uint64_t user_ptr, char *dst, size_t cap) {
  size_t i;
  const char *src = (const char *)(uintptr_t)user_ptr;

  if (user_ptr == 0 || dst == 0 || cap == 0) {
    return MYV_EINVAL;
  }
  proc_user_access_begin();
  for (i = 0; i + 1 < cap; ++i) {
    dst[i] = src[i];
    if (dst[i] == '\0') {
      proc_user_access_end();
      return MYV_EOK;
    }
  }
  dst[cap - 1] = '\0';
  proc_user_access_end();
  return MYV_ERANGE;
}

static int proc_set_pending_path(const char *path) {
  if (path == 0 || path[0] == '\0') {
    return MYV_EINVAL;
  }
  proc_copy_path(g_pending_user_path, sizeof(g_pending_user_path), path);
  g_have_pending_user_path = 1;
  return MYV_EOK;
}

static int proc_normalize_run_path(const char *src, char *dst, size_t cap) {
  size_t len = 0;
  size_t i = 0;
  int has_dot = 0;

  if (src == 0 || src[0] == '\0' || cap == 0) {
    return MYV_EINVAL;
  }
  if (src[0] != '/') {
    const char *prefix = "/bin/";
    while (prefix[len] != '\0' && len + 1 < cap) {
      dst[len] = prefix[len];
      ++len;
    }
  }
  while (src[i] != '\0' && len + 1 < cap) {
    if (src[i] == '.') {
      has_dot = 1;
    }
    dst[len++] = src[i++];
  }
  if (src[i] != '\0') {
    return MYV_ERANGE;
  }
  if (!has_dot) {
    const char *suffix = ".elf";
    size_t j = 0;
    while (suffix[j] != '\0' && len + 1 < cap) {
      dst[len++] = suffix[j++];
    }
    if (suffix[j] != '\0') {
      return MYV_ERANGE;
    }
  }
  dst[len] = '\0';
  return MYV_EOK;
}

static int proc_read_vfs_file(const char *path, uint8_t **out_data, uint64_t *out_size) {
  struct vnode node;
  const struct mount *mount = vfs_root_mount();
  uint8_t *buffer;
  uint32_t size = 0;
  int rc;

  if (mount == 0 || !mount->mounted || mount->ops == 0) {
    return MYV_ENODEV;
  }
  rc = mount->ops->lookup(path, &node);
  if (rc != MYV_EOK) {
    return rc;
  }
  if (node.type != VFS_NODE_FILE || node.size == 0 || node.size > PROC_READ_CAP) {
    return MYV_ESTATE;
  }

  buffer = (uint8_t *)(uintptr_t)kmalloc((size_t)node.size + 1U);
  if (buffer == 0) {
    return MYV_ESTATE;
  }
  rc = mount->ops->read(path, (char *)(void *)buffer, node.size + 1U, &size);
  if (rc != MYV_EOK) {
    kfree((void *)(uintptr_t)buffer);
    return rc;
  }
  *out_data = buffer;
  *out_size = size;
  return MYV_EOK;
}

static int proc_create_task_from_blob(const char *display_name, const uint8_t *data, uint64_t size) {
  const struct elf64_ehdr *ehdr = (const struct elf64_ehdr *)(const void *)data;
  const struct elf64_phdr *phdrs;
  uint64_t load_lo = ~0UL;
  uint64_t load_hi = 0;
  uint64_t i;
  int slot;
  uint64_t kernel_stack_base;

  if (!proc_validate_elf(data, size)) {
    return MYV_EINVAL;
  }
  if (ehdr->e_phoff + (uint64_t)ehdr->e_phnum * sizeof(struct elf64_phdr) > size) {
    return MYV_EINVAL;
  }

  slot = proc_alloc_slot();
  if (slot < 0) {
    return MYV_ESTATE;
  }
  kernel_stack_base = (uint64_t)(uintptr_t)kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  if (kernel_stack_base == 0) {
    return MYV_ESTATE;
  }

  phdrs = (const struct elf64_phdr *)(const void *)(data + ehdr->e_phoff);
  for (i = 0; i < (uint64_t)ehdr->e_phnum; ++i) {
    const struct elf64_phdr *ph = &phdrs[i];
    uint64_t seg_start;
    uint64_t seg_end;
    int rc;

    if (ph->p_type != UAPP_ELF_PT_LOAD || ph->p_memsz == 0) {
      continue;
    }
    if (ph->p_offset + ph->p_filesz > size) {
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
           (const void *)(uintptr_t)(data + ph->p_offset),
           (size_t)ph->p_filesz);
    proc_user_access_end();

    if (seg_start < load_lo) {
      load_lo = seg_start;
    }
    if (seg_end > load_hi) {
      load_hi = seg_end;
    }
  }

  if (load_hi <= load_lo) {
    return MYV_EINVAL;
  }

  g_users[slot].proc.pid = g_proc_model.next_pid++;
  g_users[slot].proc.state = PROC_READY;
  proc_copy_name(g_users[slot].proc.name, display_name);
  g_users[slot].proc.page_table_root = paging_get_info()->root_pt_pa;
  g_users[slot].proc.kernel_stack_base = kernel_stack_base;
  g_users[slot].proc.kernel_stack_top = kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_users[slot].proc.seed.kernel_sp_top = g_users[slot].proc.kernel_stack_top;
  g_users[slot].proc.image.user_stack_top = proc_stack_top_for_slot(slot);
  g_users[slot].proc.image.user_stack_limit = proc_stack_limit_for_slot(slot);
  g_users[slot].proc.image.load_base = load_lo;
  g_users[slot].proc.image.image_bytes = load_hi - load_lo;
  g_users[slot].proc.image.has_user_image = 1;
  g_users[slot].proc.flags = PROC_FLAG_USER;

  if (proc_map_user_range(g_users[slot].proc.image.user_stack_limit,
                          g_users[slot].proc.image.user_stack_top,
                          PAGING_PAGE_READ | PAGING_PAGE_WRITE) != MYV_EOK) {
    return MYV_ESTATE;
  }

  proc_user_access_begin();
  memset((void *)(uintptr_t)g_users[slot].proc.image.user_stack_limit,
         0,
         (size_t)PROC_MODEL_USER_STACK_SIZE);
  proc_user_access_end();

  memset(&g_users[slot].frame, 0, sizeof(g_users[slot].frame));
  g_users[slot].frame.gpr[2] = g_users[slot].proc.image.user_stack_top;
  g_users[slot].frame.sepc = ehdr->e_entry;
  g_users[slot].frame.sstatus = (csr_read_sstatus() | SSTATUS_SPIE) & ~SSTATUS_SPP;
  g_users[slot].proc.seed.entry_pc = ehdr->e_entry;
  g_users[slot].proc.seed.user_sp_top = g_users[slot].proc.image.user_stack_top;

  g_loadtest_result.entry = ehdr->e_entry;
  g_loadtest_result.user_stack_top = g_users[slot].proc.image.user_stack_top;
  g_loadtest_result.user_stack_limit = g_users[slot].proc.image.user_stack_limit;
  g_loadtest_result.load_base = load_lo;
  g_loadtest_result.load_end = load_hi;
  return slot;
}

static int proc_create_task_from_path(const char *path) {
  uint8_t *data = 0;
  uint64_t size = 0;
  int slot;
  int rc = proc_read_vfs_file(path, &data, &size);

  if (rc != MYV_EOK) {
    return rc;
  }
  slot = proc_create_task_from_blob(proc_basename(path), data, size);
  kfree((void *)(uintptr_t)data);
  return slot;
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

static void proc_schedule_until_quiescent(void) {
  while (proc_any_user_alive()) {
    int next;

    proc_timer_queue_wake_ready();
    next = proc_find_next_ready_slot();
    if (next >= 0) {
      g_current_slot = next;
      proc_set_current(&g_users[next].proc, PROC_RUNNING);
      g_run_event = PROC_RUN_NONE;
      ++g_loadtest_result.scheduler_passes;
      proc_enter_user(&g_users[next].frame, &g_kernel_resume_frame, g_users[next].proc.kernel_stack_top);
      if (g_users[next].proc.state == PROC_RUNNING) {
        g_users[next].proc.state = PROC_READY;
      }
      continue;
    }

    proc_set_current(&g_idle_proc, PROC_RUNNING);
    csr_set_sstatus_bits(SSTATUS_SIE);
    __asm__ volatile("wfi");
    if (g_idle_proc.state == PROC_RUNNING) {
      g_idle_proc.state = PROC_READY;
    }
  }
}

static int proc_run_path_once(const char *path, int verbose) {
  int slot;

  proc_reset_user_world();
  slot = proc_create_task_from_path(path);
  if (slot < 0) {
    if (verbose) {
      log_printf("loader: failed to open %s rc=%lu (%s)\n", path, (uint64_t)(unsigned long)(-slot), error_string(slot));
    }
    return slot;
  }

  g_boot_proc.state = PROC_BLOCKED;
  g_user_trap_active = 1;
  g_proc_model.has_real_user_process = 1;

  if (verbose) {
    log_printf("loader: path=%s entry=0x%lx user_stack=[0x%lx,0x%lx) load_range=[0x%lx,0x%lx)\n",
               path,
               g_loadtest_result.entry,
               g_loadtest_result.user_stack_limit,
               g_loadtest_result.user_stack_top,
               g_loadtest_result.load_base,
               g_loadtest_result.load_end);
  }

  proc_schedule_until_quiescent();

  g_user_trap_active = 0;
  proc_set_current(&g_boot_proc, PROC_RUNNING);
  g_loadtest_result.completed = 1;

  if (verbose) {
    log_printf("loader: path=%s exit_code=%lu bytes_written=%lu schedules=%lu forks=%lu yields=%lu sleeps=%lu timeslices=%lu\n",
               path,
               g_loadtest_result.exit_code,
               g_loadtest_result.bytes_written,
               g_loadtest_result.scheduler_passes,
               g_loadtest_result.fork_count,
               g_loadtest_result.yield_count,
               g_loadtest_result.sleep_count,
               g_loadtest_result.timeslice_count);
  }
  return MYV_EOK;
}

void proc_init(void) {
  void *idle_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  void *kernel_stack = kmalloc((size_t)PROC_KERNEL_STACK_SIZE);

  memset(&g_idle_proc, 0, sizeof(g_idle_proc));
  memset(&g_boot_proc, 0, sizeof(g_boot_proc));
  memset(&g_proc_model, 0, sizeof(g_proc_model));
  memset(&g_kernel_resume_frame, 0, sizeof(g_kernel_resume_frame));
  proc_reset_user_world();
  g_pending_user_path[0] = '\0';
  g_have_pending_user_path = 0;
  g_user_shell_session = 0;
  g_run_event = PROC_RUN_NONE;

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
  g_boot_proc.seed.kernel_sp_top = g_boot_proc.kernel_stack_top;
  g_boot_proc.flags = PROC_FLAG_KERNEL;

  proc_set_current(&g_boot_proc, PROC_RUNNING);
  g_proc_model.next_pid = PROC_PID_MIN + 1;
  g_proc_model.current_pid = g_boot_proc.pid;
  g_proc_model.init_pid = g_boot_proc.pid;
  g_proc_model.idle_pid = g_idle_proc.pid;
  g_proc_model.current_state = g_boot_proc.state;
  g_proc_model.has_real_user_process = 0;

  log_printf("proc init: bootstrap pid=%lu name=%s idle pid=%lu fs-loader=yes user-shell-default=/bin/ush.elf\n",
             g_boot_proc.pid,
             g_boot_proc.name,
             g_idle_proc.pid);
}
void proc_print_model(void) {
  log_printf("process model:\n");
  log_printf("  boot path: blk -> devmgr -> virtio-net register -> fat32 -> vfs -> fs loader -> /bin/ush.elf user shell\n");
  log_printf("  shell model: builtins ls/cat/run/fsck/devplan/netdev/netinfo/netstat/ipconfig/ping/devdiag/netfuture/halt; kernel shell remains fallback-only\n");
  log_printf("  exec path: programs are loaded from FAT32 /bin files instead of the embedded ELF path\n");  log_printf("  current execution entity: pid=%lu name=%s state=%s\n",
             g_current->pid, g_current->name, proc_state_name(g_current->state));
}

void proc_print_ps(void) {
  int i;
  log_printf("process table:\n");
  proc_print_one(&g_idle_proc);
  proc_print_one(&g_boot_proc);
  for (i = 0; i < PROC_MAX_USER_TASKS; ++i) {
    if (g_users[i].used) {
      proc_print_one(&g_users[i].proc);
    }
  }
  log_printf("  current pid=%lu next_pid=%lu pending_user_path=%s\n",
             g_proc_model.current_pid,
             g_proc_model.next_pid,
             g_have_pending_user_path ? g_pending_user_path : "(none)");
}

void proc_print_timer_queue(void) {
  int i;
  int any = 0;
  log_printf("timer queue:\n");
  for (i = 0; i < PROC_MAX_USER_TASKS; ++i) {
    if (!g_timer_wait[i].active || g_timer_wait[i].proc == 0) {
      continue;
    }
    any = 1;
    log_printf("  pid=%lu name=%s state=%s remaining_ticks=%lu wake_tick=%lu reason=sleep\n",
               g_timer_wait[i].proc->pid,
               g_timer_wait[i].proc->name,
               proc_state_name(g_timer_wait[i].proc->state),
               g_timer_wait[i].wake_tick > clock_tick_count() ? g_timer_wait[i].wake_tick - clock_tick_count() : 0,
               g_timer_wait[i].wake_tick);
  }
  if (!any) {
    log_printf("  empty\n");
  }
}

int proc_run_loadtest(void) {
  int rc = proc_run_path_once("/bin/pcdemo.elf", 1);
  if (rc == MYV_EOK) {
    log_printf("loadtest: filesystem loader summary produced=%lu consumed=%lu forks=%lu sem_waits=%lu sem_wakes=%lu buffer_capacity=1 switched=%s\n",
               (uint64_t)g_pc_runtime.next_item,
               (uint64_t)g_pc_runtime.consumed_total,
               g_loadtest_result.fork_count,
               g_loadtest_result.semaphore_waits,
               g_loadtest_result.semaphore_wakes,
               g_loadtest_result.did_switch ? "yes" : "no");
  }
  return rc;
}

int proc_boot_user_shell(void) {
  int rc = MYV_EOK;

  if (vfs_root_mount() == 0 || !vfs_root_mount()->mounted) {
    return MYV_ENODEV;
  }

  g_user_shell_session = 1;
  g_have_pending_user_path = 0;
  proc_set_pending_path("/bin/ush.elf");

  while (g_have_pending_user_path) {
    char launch_path[PROC_PATH_CAP];
    int launching_shell;

    proc_copy_path(launch_path, sizeof(launch_path), g_pending_user_path);
    g_pending_user_path[0] = '\0';
    g_have_pending_user_path = 0;
    launching_shell = strcmp(launch_path, "/bin/ush.elf") == 0;

    rc = proc_run_path_once(launch_path, 1);
    if (rc != MYV_EOK) {
      if (!launching_shell) {
        log_printf("user session: falling back to /bin/ush.elf after run failure\n");
        (void)proc_set_pending_path("/bin/ush.elf");
        continue;
      }
      break;
    }

    if (g_have_pending_user_path) {
      continue;
    }
    if (launching_shell) {
      break;
    }
    (void)proc_set_pending_path("/bin/ush.elf");
  }

  g_user_shell_session = 0;
  return rc;
}

int proc_handle_timer_interrupt(struct trap_frame *frame) {
  proc_timer_queue_wake_ready();
  if (!g_user_trap_active || g_current_slot < 0) {
    return 0;
  }
  if (g_current != &g_users[g_current_slot].proc) {
    return 0;
  }
  if ((frame->sstatus & SSTATUS_SPP) != 0) {
    return 0;
  }

  g_users[g_current_slot].frame = *frame;
  if (g_users[g_current_slot].proc.state == PROC_RUNNING) {
    g_users[g_current_slot].proc.state = PROC_READY;
  }
  g_loadtest_result.timeslice_count += 1;
  g_loadtest_result.did_switch = 1;
  g_run_event = PROC_RUN_TIMESLICE;
  *frame = g_kernel_resume_frame;
  return 1;
}

static int proc_do_fork(struct trap_frame *frame) {
  int parent_slot = g_current_slot;
  int child_slot = proc_alloc_slot();
  uint64_t kernel_stack_base;

  if (parent_slot < 0 || child_slot < 0) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)-1;
    return 1;
  }

  kernel_stack_base = (uint64_t)(uintptr_t)kmalloc((size_t)PROC_KERNEL_STACK_SIZE);
  if (kernel_stack_base == 0) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)-1;
    return 1;
  }

  g_users[child_slot].proc = g_users[parent_slot].proc;
  g_users[child_slot].proc.pid = g_proc_model.next_pid++;
  g_users[child_slot].proc.kernel_stack_base = kernel_stack_base;
  g_users[child_slot].proc.kernel_stack_top = kernel_stack_base + PROC_KERNEL_STACK_SIZE;
  g_users[child_slot].proc.seed.kernel_sp_top = g_users[child_slot].proc.kernel_stack_top;
  g_users[child_slot].proc.image.user_stack_top = proc_stack_top_for_slot(child_slot);
  g_users[child_slot].proc.image.user_stack_limit = proc_stack_limit_for_slot(child_slot);
  g_users[child_slot].proc.state = PROC_READY;

  if (proc_map_user_range(g_users[child_slot].proc.image.user_stack_limit,
                          g_users[child_slot].proc.image.user_stack_top,
                          PAGING_PAGE_READ | PAGING_PAGE_WRITE) != MYV_EOK) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)-1;
    return 1;
  }

  g_users[child_slot].frame = *frame;
  g_users[child_slot].frame.sepc += 4;
  g_users[child_slot].frame.gpr[10] = 0;
  proc_copy_and_relocate_stack(parent_slot, child_slot, &g_users[child_slot].frame);

  frame->sepc += 4;
  frame->gpr[10] = g_users[child_slot].proc.pid;
  g_loadtest_result.fork_count += 1;
  g_loadtest_result.did_switch = 1;
  return 1;
}

static int proc_sys_ls(const char *path) {
  struct vnode entries[16];
  size_t count = 0;
  size_t i;
  const struct mount *mount = vfs_root_mount();
  int rc;

  if (mount == 0 || !mount->mounted || mount->ops == 0) {
    return MYV_ENODEV;
  }
  rc = mount->ops->list(path, entries, sizeof(entries) / sizeof(entries[0]), &count);
  if (rc != MYV_EOK) {
    log_printf("ls: path=%s rc=%lu (%s)\n", path, (uint64_t)(unsigned long)rc, error_string(rc));
    return rc;
  }
  log_printf("ls %s:\n", path);
  for (i = 0; i < count; ++i) {
    log_printf("  %s%s size=%lu\n",
               entries[i].path,
               entries[i].type == VFS_NODE_DIR ? "/" : "",
               (uint64_t)entries[i].size);
  }
  return MYV_EOK;
}
static int proc_sys_cat(const char *path) {
  char buffer[256];
  uint32_t size = 0;
  const struct mount *mount = vfs_root_mount();
  int rc;

  if (mount == 0 || !mount->mounted || mount->ops == 0) {
    return MYV_ENODEV;
  }
  rc = mount->ops->read(path, buffer, sizeof(buffer), &size);
  if (rc != MYV_EOK) {
    log_printf("cat: path=%s rc=%lu (%s)\n", path, (uint64_t)(unsigned long)rc, error_string(rc));
    return rc;
  }
  log_printf("cat %s size=%lu\n", path, (uint64_t)size);
  log_printf("%s\n", buffer);
  return MYV_EOK;
}

int proc_handle_user_trap(struct trap_frame *frame) {
  uint64_t syscall_nr;
  int sem_id;

  if (!g_user_trap_active || g_current_slot < 0) {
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
    frame->sepc += 4;
    g_loadtest_result.exit_code = (int)frame->gpr[10];
    g_users[g_current_slot].proc.state = PROC_ZOMBIE;
    g_run_event = PROC_RUN_EXITED;
    g_loadtest_result.did_switch = 1;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_YIELD) {
    frame->sepc += 4;
    frame->gpr[10] = 0;
    g_users[g_current_slot].frame = *frame;
    g_users[g_current_slot].proc.state = PROC_READY;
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
    g_users[g_current_slot].frame = *frame;
    g_users[g_current_slot].proc.state = PROC_BLOCKED;
    g_users[g_current_slot].wait_reason = PROC_WAIT_SLEEP;
    proc_timer_queue_insert(g_current_slot, sleep_ticks);
    g_loadtest_result.sleep_count += 1;
    g_loadtest_result.did_switch = 1;
    g_run_event = PROC_RUN_BLOCKED;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_FORK) {
    return proc_do_fork(frame);
  }

  if (syscall_nr == PROC_SYSCALL_SEM_INIT) {
    sem_id = (int)frame->gpr[10];
    if (sem_id >= 0 && sem_id < PROC_MAX_SEMAPHORES) {
      g_sems[sem_id].initialized = 1;
      g_sems[sem_id].value = (int)frame->gpr[11];
      g_sems[sem_id].waiter_count = 0;
      frame->gpr[10] = 0;
      if (sem_id == 0 || sem_id == 1 || sem_id == 2) {
        g_pc_runtime.producer_count = 2;
        g_pc_runtime.consumer_count = 2;
      }
    } else {
      frame->gpr[10] = (uint64_t)-1;
    }
    frame->sepc += 4;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_SEM_WAIT) {
    sem_id = (int)frame->gpr[10];
    frame->sepc += 4;
    if (sem_id < 0 || sem_id >= PROC_MAX_SEMAPHORES || !g_sems[sem_id].initialized) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    if (g_sems[sem_id].value > 0) {
      g_sems[sem_id].value -= 1;
      frame->gpr[10] = 0;
      return 1;
    }
    g_users[g_current_slot].frame = *frame;
    g_users[g_current_slot].proc.state = PROC_BLOCKED;
    g_users[g_current_slot].wait_reason = PROC_WAIT_SEM_BASE + (uint64_t)sem_id;
    g_sems[sem_id].waiters[g_sems[sem_id].waiter_count++] = g_current_slot;
    g_loadtest_result.semaphore_waits += 1;
    g_loadtest_result.did_switch = 1;
    g_run_event = PROC_RUN_BLOCKED;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_SEM_POST) {
    sem_id = (int)frame->gpr[10];
    frame->sepc += 4;
    if (sem_id < 0 || sem_id >= PROC_MAX_SEMAPHORES || !g_sems[sem_id].initialized) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    proc_sem_wake_one(sem_id);
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_PRODUCE_RESERVE) {
    frame->sepc += 4;
    if (g_pc_runtime.shutdown || g_pc_runtime.next_item >= g_pc_runtime.total_target) {
      frame->gpr[10] = 0;
    } else {
      g_pc_runtime.next_item += 1;
      frame->gpr[10] = (uint64_t)g_pc_runtime.next_item;
    }
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_BUFFER_PUT) {
    frame->sepc += 4;
    g_pc_runtime.buffer_item = (int)frame->gpr[10];
    g_pc_runtime.buffer_full = 1;
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_BUFFER_GET) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)g_pc_runtime.buffer_item;
    g_pc_runtime.buffer_item = 0;
    g_pc_runtime.buffer_full = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_CONSUME_COMMIT) {
    frame->sepc += 4;
    if (!g_pc_runtime.shutdown && g_pc_runtime.consumed_total < g_pc_runtime.total_target) {
      g_pc_runtime.consumed_total += 1;
    }
    if (g_pc_runtime.consumed_total >= g_pc_runtime.total_target) {
      g_pc_runtime.shutdown = 1;
      proc_pc_shutdown_release();
      frame->gpr[10] = 1;
    } else {
      frame->gpr[10] = 0;
    }
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_SHOULD_STOP) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)g_pc_runtime.shutdown;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PC_CLAIM_ROLE) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)g_pc_runtime.next_role_claim;
    g_pc_runtime.next_role_claim += 1;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_GETC) {
    frame->sepc += 4;
    frame->gpr[10] = (uint64_t)console_getc();
    return 1;
  }
  if (syscall_nr == PROC_SYSCALL_LS) {
    char path[PROC_PATH_CAP];
    int rc = proc_copy_user_string(frame->gpr[10], path, sizeof(path));
    frame->sepc += 4;
    if (rc != MYV_EOK) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    if (path[0] == '\0') {
      proc_copy_path(path, sizeof(path), "/");
    }
    frame->gpr[10] = (uint64_t)proc_sys_ls(path);
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_CAT) {
    char path[PROC_PATH_CAP];
    int rc = proc_copy_user_string(frame->gpr[10], path, sizeof(path));
    frame->sepc += 4;
    if (rc != MYV_EOK) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    frame->gpr[10] = (uint64_t)proc_sys_cat(path);
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_RUN) {
    char path[PROC_PATH_CAP];
    char normalized[PROC_PATH_CAP];
    int rc = proc_copy_user_string(frame->gpr[10], path, sizeof(path));
    frame->sepc += 4;
    if (rc != MYV_EOK || !g_user_shell_session || proc_normalize_run_path(path, normalized, sizeof(normalized)) != MYV_EOK) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    (void)proc_set_pending_path(normalized);
    g_users[g_current_slot].proc.state = PROC_ZOMBIE;
    g_loadtest_result.did_switch = 1;
    g_run_event = PROC_RUN_EXITED;
    frame->gpr[10] = 0;
    *frame = g_kernel_resume_frame;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_FSCK) {
    frame->sepc += 4;
    fat_print_fsck();
    frame->gpr[10] = 0;
    return 1;
  }
  if (syscall_nr == PROC_SYSCALL_DEVPLAN) {
    frame->sepc += 4;
    devmgr_print_plan();
    devmgr_print_registry();
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_NETDEV) {
    frame->sepc += 4;
    net_print_info();
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_NETINFO) {
    frame->sepc += 4;
    net_print_info();
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_NETSTAT) {
    frame->sepc += 4;
    net_print_status();
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_IPCONFIG) {
    char ifname[PROC_PATH_CAP];
    char ipv4[PROC_PATH_CAP];
    char netmask[PROC_PATH_CAP];
    int rc_ifname = proc_copy_user_string(frame->gpr[10], ifname, sizeof(ifname));
    int rc_ipv4 = proc_copy_user_string(frame->gpr[11], ipv4, sizeof(ipv4));
    int rc_netmask = proc_copy_user_string(frame->gpr[12], netmask, sizeof(netmask));
    frame->sepc += 4;
    if (rc_ifname != MYV_EOK || rc_ipv4 != MYV_EOK || rc_netmask != MYV_EOK) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    frame->gpr[10] = (uint64_t)net_configure_ipv4(ifname, ipv4, netmask);
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_PING) {
    char dest[PROC_PATH_CAP];
    int rc = proc_copy_user_string(frame->gpr[10], dest, sizeof(dest));
    uint32_t count = (uint32_t)frame->gpr[11];
    frame->sepc += 4;
    if (rc != MYV_EOK) {
      frame->gpr[10] = (uint64_t)-1;
      return 1;
    }
    frame->gpr[10] = (uint64_t)net_ping(dest, count);
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_DEVDIAG) {
    frame->sepc += 4;
    devmgr_print_diag();
    net_print_diag();
    frame->gpr[10] = 0;
    return 1;
  }

  if (syscall_nr == PROC_SYSCALL_NETFUTURE) {
    frame->sepc += 4;
    devmgr_print_future();
    net_print_future();
    frame->gpr[10] = 0;
    return 1;
  }


  if (syscall_nr == PROC_SYSCALL_SHUTDOWN) {
    frame->sepc += 4;
    log_printf("shutdown requested from user space\n");
    sbi_shutdown();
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








