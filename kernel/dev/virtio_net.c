#include "net.h"

#include "device.h"
#include "error.h"
#include "log.h"
#include "string.h"

#define VIRTIO_MMIO_FIRST_BASE 0x10001000UL
#define VIRTIO_MMIO_STEP 0x1000UL
#define VIRTIO_MMIO_SLOT_COUNT 8UL

#define VIRTIO_MAGIC_VALUE 0x74726976UL
#define VIRTIO_VERSION_1 1UL
#define VIRTIO_VERSION_2 2UL
#define VIRTIO_DEVICE_ID_NET 1UL
#define VIRTIO_VENDOR_QEMU 0x554d4551UL

#define VIRTIO_MMIO_MAGIC_VALUE 0x000UL
#define VIRTIO_MMIO_VERSION 0x004UL
#define VIRTIO_MMIO_DEVICE_ID 0x008UL
#define VIRTIO_MMIO_VENDOR_ID 0x00cUL

static struct net_device_info g_net0;
static struct myv_device *g_registered_device;

static uint32_t net_mmio_read32(uint64_t base, uint64_t offset) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)(base + offset);
  return *reg;
}

static uint64_t net_probe_slot_base(uint32_t *out_version, uint32_t *out_slot) {
  uint32_t slot;

  for (slot = 0; slot < (uint32_t)VIRTIO_MMIO_SLOT_COUNT; ++slot) {
    uint64_t base = VIRTIO_MMIO_FIRST_BASE + (uint64_t)slot * VIRTIO_MMIO_STEP;
    uint32_t magic = net_mmio_read32(base, VIRTIO_MMIO_MAGIC_VALUE);
    uint32_t version = net_mmio_read32(base, VIRTIO_MMIO_VERSION);
    uint32_t device_id = net_mmio_read32(base, VIRTIO_MMIO_DEVICE_ID);
    uint32_t vendor_id = net_mmio_read32(base, VIRTIO_MMIO_VENDOR_ID);

    if (magic == VIRTIO_MAGIC_VALUE &&
        (version == VIRTIO_VERSION_1 || version == VIRTIO_VERSION_2) &&
        device_id == VIRTIO_DEVICE_ID_NET &&
        vendor_id == VIRTIO_VENDOR_QEMU) {
      *out_version = version;
      *out_slot = slot;
      return base;
    }
  }

  *out_version = 0;
  *out_slot = 0;
  return 0;
}

void net_init(void) {
  struct myv_device device;
  uint32_t version = 0;
  uint32_t slot = 0;
  uint64_t base;

  memset(&g_net0, 0, sizeof(g_net0));
  memset(&device, 0, sizeof(device));
  g_registered_device = 0;

  base = net_probe_slot_base(&version, &slot);
  if (base == 0) {
    log_printf("net init: virtio-net not present on the current QEMU virt boot command line\n");
    return;
  }

  memcpy(g_net0.ifname, "eth0", 5);
  memcpy(g_net0.device_name, "virtio-net0", 12);
  memcpy(g_net0.device_type, "virtio-net", 11);
  g_net0.present = 1;
  g_net0.registered = 1;
  g_net0.driver_ready = 0;
  g_net0.transport_version = version;
  g_net0.slot_index = slot;
  g_net0.mmio_base = base;
  g_net0.irq_line = 1;

  memcpy(device.name, g_net0.device_name, sizeof(device.name));
  memcpy(device.class_name, "net", 4);
  memcpy(device.bus_name, "virtio-mmio", 11);
  memcpy(device.driver_name, "virtio-net", 11);
  device.class_id = DEV_CLASS_NET;
  device.state = DEV_STATE_REGISTERED;
  device.slot_index = slot;
  device.mmio_base = base;
  device.irq_line = g_net0.irq_line;
  if (devmgr_register(&device, &g_registered_device) != MYV_EOK) {
    g_net0.registered = 0;
    g_net0.present = 0;
    error_log("net_init register", MYV_ESTATE);
    return;
  }

  log_printf("net init: device=%s if=%s slot=%lu mmio=0x%lx version=%lu registered=yes rx-tx-deferred=yes\n",
             g_net0.device_name,
             g_net0.ifname,
             (uint64_t)g_net0.slot_index,
             g_net0.mmio_base,
             (uint64_t)g_net0.transport_version);
}

void net_print_status(void) {
  log_printf("network device status:\n");
  log_printf("  registration=%s present=%s driver_ready=%s\n",
             g_net0.registered ? "yes" : "no",
             g_net0.present ? "yes" : "no",
             g_net0.driver_ready ? "yes" : "no");
  log_printf("  name=%s ifname=%s type=%s\n",
             g_net0.present ? g_net0.device_name : "(none)",
             g_net0.present ? g_net0.ifname : "(none)",
             g_net0.present ? g_net0.device_type : "virtio-net");
  log_printf("  summary: platform fixed to QEMU riscv64 virt, unified device object registered before the future net stack binds\n");
  log_printf("  transport: bus=virtio-mmio slot=%lu mmio=0x%lx version=%lu irq=%lu\n",
             (uint64_t)g_net0.slot_index,
             g_net0.mmio_base,
             (uint64_t)g_net0.transport_version,
             g_net0.irq_line);
  log_printf("  deferred work: feature negotiation, virtqueues, RX/TX path, interrupts, protocol stack, and user networking syscalls\n");
}

const struct net_device_info *net_primary_info(void) {
  return &g_net0;
}
