#include "syscall.h"

int main(void) {
  static const char *lines[] = {
      "yielddemo iteration 1/5\n",
      "yielddemo iteration 2/5\n",
      "yielddemo iteration 3/5\n",
      "yielddemo iteration 4/5\n",
      "yielddemo iteration 5/5\n",
  };
  unsigned long i;

  for (i = 0; i < 5; ++i) {
    printf(lines[i]);
    if (i < 4) {
      user_yield();
    }
  }

  return 0;
}
