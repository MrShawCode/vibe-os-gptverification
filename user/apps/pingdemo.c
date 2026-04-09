#include "syscall.h"

int main(void) {
  printf("pingdemo: configuring eth0 to 10.0.2.15/24\n");
  if (user_ipconfig("eth0", "10.0.2.15", "255.255.255.0") != 0) {
    printf("pingdemo: ipconfig failed\n");
    return 1;
  }

  printf("pingdemo: pinging 10.0.2.2 once\n");
  if (user_ping("10.0.2.2", 1) != 0) {
    printf("pingdemo: ping failed\n");
    return 1;
  }

  printf("pingdemo: done\n");
  return 0;
}
