#ifndef MYVIBEOS_NET_H
#define MYVIBEOS_NET_H

#include "device.h"
#include "types.h"

struct net_device_info {
  int present;
  int registered;
  int driver_ready;
  char ifname[16];
  char device_name[16];
  char device_type[16];
  uint32_t transport_version;
  uint32_t slot_index;
  uint64_t mmio_base;
  uint64_t irq_line;
};

void net_init(void);
void net_print_status(void);
const struct net_device_info *net_primary_info(void);

#endif
