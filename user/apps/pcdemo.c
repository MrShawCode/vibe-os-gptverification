#include "syscall.h"

#define SEM_EMPTY 0
#define SEM_FULL 1
#define SEM_MUTEX 2

static void producer_loop(void) {
  for (;;) {
    int item = user_pc_produce_reserve();
    if (item <= 0) {
      return;
    }
    user_sem_wait(SEM_EMPTY);
    if (user_pc_should_stop()) {
      user_sem_post(SEM_EMPTY);
      return;
    }
    user_sem_wait(SEM_MUTEX);
    user_pc_buffer_put(item);
    user_sem_post(SEM_MUTEX);
    user_sem_post(SEM_FULL);
    user_yield();
  }
}

static void consumer_loop(void) {
  for (;;) {
    user_sem_wait(SEM_FULL);
    user_sem_wait(SEM_MUTEX);
    if (user_pc_should_stop()) {
      user_sem_post(SEM_MUTEX);
      user_sem_post(SEM_FULL);
      return;
    }
    {
      int item = user_pc_buffer_get();
      int done = user_pc_consume_commit(item);
      user_sem_post(SEM_MUTEX);
      user_sem_post(SEM_EMPTY);
      if (done) {
        user_sem_post(SEM_FULL);
        user_sem_post(SEM_FULL);
        return;
      }
    }
    user_yield();
  }
}

int main(void) {
  int role = -1;
  int i;

  user_sem_init(SEM_EMPTY, 1);
  user_sem_init(SEM_FULL, 0);
  user_sem_init(SEM_MUTEX, 1);

  for (i = 0; i < 4; ++i) {
    int rc = user_fork();
    if (rc == 0) {
      role = user_pc_claim_role();
      break;
    }
  }

  if (role < 0) {
    return 0;
  }
  if (role < 2) {
    producer_loop();
  } else {
    consumer_loop();
  }
  return 0;
}
