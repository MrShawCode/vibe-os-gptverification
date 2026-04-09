#ifndef MYVIBEOS_PROC_H
#define MYVIBEOS_PROC_H

#include "clock.h"
#include "paging.h"
#include "trap.h"
#include "types.h"

#define PROC_MAX_NAME 32
#define PROC_PID_IDLE 0UL
#define PROC_PID_MIN 1UL
#define PROC_PID_MAX 4095UL
#define PROC_MAX_USER_TASKS 6
#define PROC_MAX_SEMAPHORES 8
#define PROC_MODEL_USER_STACK_TOP  PAGING_USER_STACK_TOP
#define PROC_MODEL_USER_STACK_SIZE (16UL * 1024UL)
#define PROC_SCHED_TIMESLICE_TICKS 1UL
#define PROC_SCHED_TIMESLICE_TIME_UNITS CLOCK_TICK_INTERVAL
#define PROC_SLEEP_TICKS_PER_SECOND 10UL

enum proc_flag_bits {
  PROC_FLAG_IDLE = 1UL << 0,
  PROC_FLAG_KERNEL = 1UL << 1,
  PROC_FLAG_USER = 1UL << 2
};

struct proc_context_seed {
  uint64_t entry_pc;
  uint64_t kernel_sp_top;
  uint64_t user_sp_top;
};

enum proc_state {
  PROC_UNUSED = 0,
  PROC_EMBRYO,
  PROC_READY,
  PROC_RUNNING,
  PROC_BLOCKED,
  PROC_ZOMBIE
};

struct proc_image {
  uint64_t load_base;
  uint64_t image_bytes;
  uint64_t user_stack_top;
  uint64_t user_stack_limit;
  int has_user_image;
};

struct process {
  uint64_t pid;
  enum proc_state state;
  char name[PROC_MAX_NAME];
  struct proc_context_seed seed;
  struct proc_image image;
  uint64_t page_table_root;
  uint64_t kernel_stack_base;
  uint64_t kernel_stack_top;
  uint64_t flags;
};

struct proc_model_info {
  uint64_t next_pid;
  uint64_t current_pid;
  uint64_t init_pid;
  uint64_t idle_pid;
  enum proc_state current_state;
  int has_real_user_process;
};

void proc_init(void);
void proc_print_model(void);
void proc_print_ps(void);
void proc_print_timer_queue(void);
int proc_run_loadtest(void);
int proc_boot_user_shell(void);
int proc_handle_user_trap(struct trap_frame *frame);
int proc_handle_timer_interrupt(struct trap_frame *frame);
const struct process *proc_current(void);
const struct proc_model_info *proc_model_info(void);

#endif
