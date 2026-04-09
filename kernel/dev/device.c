#include "device.h"

#include "error.h"
#include "log.h"
#include "platform_virt.h"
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

void devmgr_print_diag(void) {
  log_printf("device diagnostics:\n");
  log_printf("  platform=qemu-riscv64-virt fixed-probe-window=[0x%lx,0x%lx) slots=%lu step=0x%lx\n",
             (uint64_t)QEMU_VIRT_VIRTIO_MMIO_FIRST_BASE,
             (uint64_t)(QEMU_VIRT_VIRTIO_MMIO_FIRST_BASE +
                        QEMU_VIRT_VIRTIO_MMIO_SLOT_COUNT * QEMU_VIRT_VIRTIO_MMIO_STEP),
             (uint64_t)QEMU_VIRT_VIRTIO_MMIO_SLOT_COUNT,
             (uint64_t)QEMU_VIRT_VIRTIO_MMIO_STEP);
  log_printf("  plic layout: base=0x%lx enable=0x%lx claim=0x%lx threshold=0x%lx s_context=%lu\n",
             (uint64_t)QEMU_VIRT_PLIC_BASE,
             (uint64_t)QEMU_VIRT_PLIC_ENABLE_REG,
             (uint64_t)QEMU_VIRT_PLIC_CLAIM_REG,
             (uint64_t)QEMU_VIRT_PLIC_THRESHOLD_REG,
             (uint64_t)QEMU_VIRT_PLIC_SMODE_CONTEXT);
  log_printf("  registry: initialized=%s count=%lu net_count=%lu\n",
             g_registry.initialized ? "yes" : "no",
             (uint64_t)g_registry.count,
             (uint64_t)g_registry.net_count);
  devmgr_print_registry();
}

void devmgr_print_future(void) {
  log_printf("device/net future plan:\n");
  log_printf("  platform constants: keep qemu virt MMIO/IRQ/PLIC constants in one platform header instead of per-driver literals\n");
  log_printf("  DTB parsing boundary: stage today still uses fixed qemu virt values, but parsed DTB results should flow into one platform descriptor object\n");
  log_printf("  multi-device growth: registry must evolve from one fixed table into per-bus discovery results plus stable device ids\n");
  log_printf("  multi-net growth: net stack needs an interface object per NIC with ifindex, flags, MTU, addresses, and queue bindings\n");
  log_printf("  loopback growth: add a synthetic net device class that bypasses virtio but shares the same upper stack contract\n");
  log_printf("  virtio growth: split common virtio transport helpers from blk/net frontends so future virtio-console/gpu/input can reuse them\n");
  log_printf("  protocol growth: TCP/DHCP/DNS need packet buffer ownership, timers, retransmission state, routing, and socket/session abstractions\n");
  log_printf("  fault reporting: move from printable summaries only to structured error/fault snapshots with last_error, fault_stage, and recovery policy\n");
}

const struct device_registry_info *devmgr_get_info(void) {
  return &g_registry;
}
