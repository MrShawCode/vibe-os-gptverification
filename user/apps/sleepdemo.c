#include "syscall.h"

int main(void) {
  unsigned long i;

  for (i = 0; i < 5; ++i) {
    printf("hello world\n");
    user_sleep_seconds(5);
  }

  return 0;
}
