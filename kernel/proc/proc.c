#include "heap.h"
#include "log.h"
#include "paging.h"
#include "proc.h"
#include "string.h"

#define PROC_KERNEL_STACK_SIZE (16UL * 1024UL)

static struct process g_boot_proc;
static struct proc_model_info g_proc_model;
static struct process *g_current;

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

void proc_init(void) {
  void *kernel_stack;

  memset(&g_boot_proc, 0, sizeof(g_boot_proc));
  memset(&g_proc_model, 0, sizeof(g_proc_model));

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
  log_printf("  note: no real user process exists yet; current task is a bootstrap kernel placeholder only\n");
  log_printf("  deferred capabilities: no fork/exec/wait, no user-mode isolation, no context switch, no scheduler queue yet\n");
  log_printf("  extension path: later context switch saves/restores PCB seed, loader fills image descriptor, scheduler moves state\n");
}

const struct process *proc_current(void) {
  return g_current;
}

const struct proc_model_info *proc_model_info(void) {
  return &g_proc_model;
}