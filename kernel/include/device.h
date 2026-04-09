#ifndef MYVIBEOS_DEVICE_H
#define MYVIBEOS_DEVICE_H

#include "types.h"

#define DEV_MAX_DEVICES 8U
#define DEV_CLASS_NET 1U

#define DEV_STATE_ABSENT 0U
#define DEV_STATE_DISCOVERED 1U
#define DEV_STATE_REGISTERED 2U
#define DEV_STATE_READY 3U

struct myv_device {
  char name[16];
  char class_name[16];
  char bus_name[16];
  char driver_name[16];
  uint32_t class_id;
  uint32_t state;
  uint32_t slot_index;
  uint64_t mmio_base;
  uint64_t irq_line;
};

struct device_registry_info {
  int initialized;
  uint32_t count;
  uint32_t net_count;
};

void devmgr_init(void);
int devmgr_register(const struct myv_device *device, struct myv_device **out_registered);
void devmgr_print_plan(void);
void devmgr_print_registry(void);
void devmgr_print_diag(void);
void devmgr_print_future(void);
const struct device_registry_info *devmgr_get_info(void);

#endif
