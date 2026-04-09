#include "device.h"

#include "error.h"
#include "log.h"
#include "string.h"

static struct device_registry_info g_registry;
static struct myv_device g_devices[DEV_MAX_DEVICES];

static void dev_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  if (cap != 0) {
    dst[i] = '\0';
  }
}

void devmgr_init(void) {
  memset(&g_registry, 0, sizeof(g_registry));
  memset(g_devices, 0, sizeof(g_devices));
  g_registry.initialized = 1;
  log_printf("devmgr init: platform=qemu-riscv64-virt generic-registry=yes focus=network-mainline\n");
}

int devmgr_register(const struct myv_device *device, struct myv_device **out_registered) {
  struct myv_device *slot;

  if (!g_registry.initialized || device == 0 || g_registry.count >= DEV_MAX_DEVICES) {
    return MYV_ESTATE;
  }
  slot = &g_devices[g_registry.count];
  memset(slot, 0, sizeof(*slot));
  dev_copy(slot->name, sizeof(slot->name), device->name);
  dev_copy(slot->class_name, sizeof(slot->class_name), device->class_name);
  dev_copy(slot->bus_name, sizeof(slot->bus_name), device->bus_name);
  dev_copy(slot->driver_name, sizeof(slot->driver_name), device->driver_name);
  slot->class_id = device->class_id;
  slot->state = device->state;
  slot->slot_index = device->slot_index;
  slot->mmio_base = device->mmio_base;
  slot->irq_line = device->irq_line;

  ++g_registry.count;
  if (slot->class_id == DEV_CLASS_NET) {
    ++g_registry.net_count;
  }
  if (out_registered != 0) {
    *out_registered = slot;
  }
  return MYV_EOK;
}

void devmgr_print_plan(void) {
  log_printf("device plan:\n");
  log_printf("  target platform: QEMU riscv64 virt only in this stage\n");
  log_printf("  platform-specific probing: kernel/dev/virtio_*.c scans virtio-mmio slots on the fixed virt machine\n");
  log_printf("  generic driver framework: kernel/dev/device.c owns the unified registration table and init ordering\n");
  log_printf("  device registry model: common fields = type/name/bus/driver/state/mmio/irq, one fixed table for early boot\n");
  log_printf("  network device object: kernel/include/net.h carries the net-facing view for virtio-net and future stack use\n");
  log_printf("  upper-layer contract: current stage exposes inspection only; packet I/O, protocol stack, and user sockets are deferred\n");
  log_printf("  directory split: kernel/dev for probing/driver skeletons, kernel/include for common device objects, proc syscalls/user shell for inspection\n");
  log_printf("  init order: blk -> devmgr -> virtio-net register -> fs/vfs -> proc/user shell\n");
}

void devmgr_print_registry(void) {
  uint32_t i;
  log_printf("device registry:\n");
  log_printf("  initialized=%s count=%lu net_count=%lu\n",
             g_registry.initialized ? "yes" : "no",
             (uint64_t)g_registry.count,
             (uint64_t)g_registry.net_count);
  for (i = 0; i < g_registry.count; ++i) {
    log_printf("  [%lu] name=%s class=%s bus=%s driver=%s state=%lu slot=%lu mmio=0x%lx irq=%lu\n",
               (uint64_t)i,
               g_devices[i].name,
               g_devices[i].class_name,
               g_devices[i].bus_name,
               g_devices[i].driver_name,
               (uint64_t)g_devices[i].state,
               (uint64_t)g_devices[i].slot_index,
               g_devices[i].mmio_base,
               g_devices[i].irq_line);
  }
}

const struct device_registry_info *devmgr_get_info(void) {
  return &g_registry;
}
