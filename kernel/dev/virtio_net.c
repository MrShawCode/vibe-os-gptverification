#include "net.h"

#include "debug.h"
#include "csr.h"
#include "device.h"
#include "mm.h"
#include "error.h"
#include "irq.h"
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
#define VIRTIO_MMIO_DEVICE_FEATURES 0x010UL
#define VIRTIO_MMIO_DEVICE_FEATURES_SEL 0x014UL
#define VIRTIO_MMIO_DRIVER_FEATURES 0x020UL
#define VIRTIO_MMIO_DRIVER_FEATURES_SEL 0x024UL
#define VIRTIO_MMIO_GUEST_PAGE_SIZE 0x028UL
#define VIRTIO_MMIO_QUEUE_SEL 0x030UL
#define VIRTIO_MMIO_QUEUE_NUM_MAX 0x034UL
#define VIRTIO_MMIO_QUEUE_NUM 0x038UL
#define VIRTIO_MMIO_QUEUE_ALIGN 0x03cUL
#define VIRTIO_MMIO_QUEUE_PFN 0x040UL
#define VIRTIO_MMIO_QUEUE_READY 0x044UL
#define VIRTIO_MMIO_QUEUE_NOTIFY 0x050UL
#define VIRTIO_MMIO_INTERRUPT_STATUS 0x060UL
#define VIRTIO_MMIO_INTERRUPT_ACK 0x064UL
#define VIRTIO_MMIO_STATUS 0x070UL
#define VIRTIO_MMIO_CONFIG_GENERATION 0x0fcUL
#define VIRTIO_MMIO_CONFIG 0x100UL

#define VIRTIO_STATUS_ACKNOWLEDGE 1UL
#define VIRTIO_STATUS_DRIVER 2UL
#define VIRTIO_STATUS_DRIVER_OK 4UL
#define VIRTIO_STATUS_FEATURES_OK 8UL
#define VIRTIO_STATUS_FAILED 128UL

#define VIRTIO_NET_F_MAC 5U
#define VIRTIO_NET_F_STATUS 16U
#define VIRTIO_NET_S_LINK_UP 1U
#define VIRTIO_NET_IRQ_USED_BUFFER 1U
#define VIRTIO_NET_IRQ_CONFIG 2U

#define NET_QUEUE_RX 0U
#define NET_QUEUE_TX 1U
#define NET_QUEUE_NUM 8U
#define NET_FRAME_CAP 1514U
#define NET_BUFFER_CAP 2048U
#define NET_QUEUE_PAGES 2U
#define NET_RX_SLOTS 4U
#define NET_SELFTEST_TARGET_IP 0x0a000202UL
#define NET_SELFTEST_GUEST_IP 0x0a00020fUL
#define NET_SELFTEST_SPIN 20000000UL

#define VIRTQ_DESC_F_NEXT 1U
#define VIRTQ_DESC_F_WRITE 2U

struct virtq_desc {
  uint64_t addr;
  uint32_t len;
  uint16_t flags;
  uint16_t next;
};

struct virtq_avail {
  uint16_t flags;
  uint16_t idx;
  uint16_t ring[NET_QUEUE_NUM];
};

struct virtq_used_elem {
  uint32_t id;
  uint32_t len;
};

struct virtq_used {
  uint16_t flags;
  uint16_t idx;
  struct virtq_used_elem ring[NET_QUEUE_NUM];
};

struct virtio_net_hdr {
  uint8_t flags;
  uint8_t gso_type;
  uint16_t hdr_len;
  uint16_t gso_size;
  uint16_t csum_start;
  uint16_t csum_offset;
};

struct net_queue {
  struct virtq_desc *desc;
  struct virtq_avail *avail;
  struct virtq_used *used;
  uint16_t used_idx;
  uint16_t avail_next;
};

struct net_runtime {
  struct net_queue rxq;
  struct net_queue txq;
  uint8_t *rx_pages[NET_RX_SLOTS];
  uint8_t *tx_page;
  uint8_t *last_rx_frame;
  uint32_t last_rx_len;
  uint32_t last_irq_bits;
  uint32_t selftest_attempts;
  uint32_t selftest_successes;
};

static struct net_device_info g_net0;
static struct myv_device *g_registered_device;
static struct net_runtime g_net_runtime;

static uint32_t net_mmio_read32(uint64_t base, uint64_t offset) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)(base + offset);
  return *reg;
}

static void net_mmio_write32(uint64_t base, uint64_t offset, uint32_t value) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)(base + offset);
  *reg = value;
}

static uint8_t net_mmio_read8(uint64_t base, uint64_t offset) {
  volatile uint8_t *reg = (volatile uint8_t *)(uintptr_t)(base + offset);
  return *reg;
}

static uint32_t net_hdr_len(void) {
  return (uint32_t)sizeof(struct virtio_net_hdr);
}

static void net_mmio_fence(void) {
  __asm__ volatile("fence iorw, iorw" ::: "memory");
}

static uint64_t align_up64(uint64_t value, uint64_t align) {
  return (value + align - 1) & ~(align - 1);
}

static void net_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0;
  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  if (cap != 0) {
    dst[i] = '\0';
  }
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

static uint32_t net_read_device_features(uint64_t base) {
  net_mmio_write32(base, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 0);
  return net_mmio_read32(base, VIRTIO_MMIO_DEVICE_FEATURES);
}

static void net_read_mac(uint64_t base, uint8_t mac[6]) {
  unsigned i;
  for (i = 0; i < 6U; ++i) {
    mac[i] = net_mmio_read8(base, VIRTIO_MMIO_CONFIG + i);
  }
}

static uint32_t net_read_status_bits(uint64_t base) {
  uint32_t low = net_mmio_read8(base, VIRTIO_MMIO_CONFIG + 6U);
  uint32_t high = net_mmio_read8(base, VIRTIO_MMIO_CONFIG + 7U);
  return low | (high << 8);
}

static void net_queue_attach_legacy(uint64_t base, uint32_t qidx, struct net_queue *queue) {
  uint64_t page0 = page_alloc();
  uint64_t page1 = page_alloc();
  uint64_t queue_pa;
  uint64_t avail_pa;
  uint64_t used_pa;

  if (page0 > page1) {
    uint64_t tmp = page0;
    page0 = page1;
    page1 = tmp;
  }
  MYV_ASSERT(page1 == page0 + PAGE_SIZE);

  queue_pa = page0;
  avail_pa = queue_pa + sizeof(struct virtq_desc) * NET_QUEUE_NUM;
  used_pa = align_up64(avail_pa + 4UL + 2UL * NET_QUEUE_NUM + 2UL, PAGE_SIZE);

  queue->desc = (struct virtq_desc *)(uintptr_t)queue_pa;
  queue->avail = (struct virtq_avail *)(uintptr_t)avail_pa;
  queue->used = (struct virtq_used *)(uintptr_t)used_pa;
  queue->used_idx = 0;
  queue->avail_next = 0;

  memset((void *)(uintptr_t)queue_pa, 0, PAGE_SIZE * NET_QUEUE_PAGES);

  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_SEL, qidx);
  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_NUM, NET_QUEUE_NUM);
  net_mmio_write32(base, VIRTIO_MMIO_GUEST_PAGE_SIZE, PAGE_SIZE);
  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_ALIGN, PAGE_SIZE);
  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_PFN, (uint32_t)(queue_pa >> 12));
}

static int net_setup_queues(uint64_t base) {
  unsigned i;

  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_SEL, NET_QUEUE_RX);
  if (net_mmio_read32(base, VIRTIO_MMIO_QUEUE_NUM_MAX) < NET_QUEUE_NUM) {
    return MYV_EIO;
  }
  net_queue_attach_legacy(base, NET_QUEUE_RX, &g_net_runtime.rxq);
  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_SEL, NET_QUEUE_TX);
  if (net_mmio_read32(base, VIRTIO_MMIO_QUEUE_NUM_MAX) < NET_QUEUE_NUM) {
    return MYV_EIO;
  }
  net_queue_attach_legacy(base, NET_QUEUE_TX, &g_net_runtime.txq);

  for (i = 0; i < NET_RX_SLOTS; ++i) {
    uint64_t page = page_alloc();
    if (page == 0) {
      return MYV_ESTATE;
    }
    g_net_runtime.rx_pages[i] = (uint8_t *)(uintptr_t)page;
    memset(g_net_runtime.rx_pages[i], 0, PAGE_SIZE);
    g_net_runtime.rxq.desc[i].addr = (uint64_t)(uintptr_t)g_net_runtime.rx_pages[i];
    g_net_runtime.rxq.desc[i].len = NET_BUFFER_CAP;
    g_net_runtime.rxq.desc[i].flags = VIRTQ_DESC_F_WRITE;
    g_net_runtime.rxq.desc[i].next = 0;
    g_net_runtime.rxq.avail->ring[g_net_runtime.rxq.avail->idx % NET_QUEUE_NUM] = (uint16_t)i;
    g_net_runtime.rxq.avail->idx += 1;
  }
  g_net_runtime.tx_page = (uint8_t *)(uintptr_t)page_alloc();
  if (g_net_runtime.tx_page == 0) {
    return MYV_ESTATE;
  }
  memset(g_net_runtime.tx_page, 0, PAGE_SIZE);
  g_net_runtime.txq.desc[0].addr = (uint64_t)(uintptr_t)g_net_runtime.tx_page;
  g_net_runtime.txq.desc[0].len = 0;
  g_net_runtime.txq.desc[0].flags = 0;
  g_net_runtime.txq.desc[0].next = 0;

  g_net0.rx_queue_size = NET_QUEUE_NUM;
  g_net0.tx_queue_size = NET_QUEUE_NUM;
  net_mmio_fence();
  net_mmio_write32(base, VIRTIO_MMIO_QUEUE_NOTIFY, NET_QUEUE_RX);
  return MYV_EOK;
}

static void net_ack_interrupt_status(uint32_t irq_status) {
  if (irq_status != 0) {
    net_mmio_write32(g_net0.mmio_base, VIRTIO_MMIO_INTERRUPT_ACK, irq_status);
  }
}

static int net_process_rx_used(void) {
  int got_frame = 0;
  int recycled = 0;
  uint32_t hdr_len = net_hdr_len();

  while (g_net_runtime.rxq.used->idx != g_net_runtime.rxq.used_idx) {
    struct virtq_used_elem *elem = &g_net_runtime.rxq.used->ring[g_net_runtime.rxq.used_idx % NET_QUEUE_NUM];
    uint32_t id = elem->id;
    uint32_t len = elem->len;
    uint8_t *buf;
    uint8_t *frame;

    ++g_net_runtime.rxq.used_idx;
    if (id >= NET_RX_SLOTS) {
      ++g_net0.rx_errors;
      continue;
    }
    if (len <= hdr_len || len > NET_BUFFER_CAP) {
      ++g_net0.rx_errors;
    } else {
      buf = g_net_runtime.rx_pages[id];
      frame = buf + hdr_len;
      g_net_runtime.last_rx_frame = frame;
      g_net_runtime.last_rx_len = len - hdr_len;
      g_net0.rx_packets += 1;
      g_net0.rx_bytes += g_net_runtime.last_rx_len;
      got_frame = 1;
      if (g_net_runtime.last_rx_len >= 14U && frame[12] == 0x08U && frame[13] == 0x06U) {
        net_copy(g_net0.last_rx_summary, sizeof(g_net0.last_rx_summary), "arp");
      } else {
        net_copy(g_net0.last_rx_summary, sizeof(g_net0.last_rx_summary), "ethernet");
      }
    }

    g_net_runtime.rxq.avail->ring[g_net_runtime.rxq.avail->idx % NET_QUEUE_NUM] = (uint16_t)id;
    g_net_runtime.rxq.avail->idx += 1;
    recycled = 1;
  }
  if (recycled) {
    net_mmio_fence();
    net_mmio_write32(g_net0.mmio_base, VIRTIO_MMIO_QUEUE_NOTIFY, NET_QUEUE_RX);
  }
  return got_frame;
}

static void net_process_tx_used(void) {
  while (g_net_runtime.txq.used->idx != g_net_runtime.txq.used_idx) {
    ++g_net_runtime.txq.used_idx;
  }
}

static void net_service_queues(const char *source, uint32_t irq_status) {
  net_copy(g_net0.last_irq_source, sizeof(g_net0.last_irq_source), source);
  g_net0.last_irq_status = irq_status;
  g_net_runtime.last_irq_bits = irq_status;
  if (irq_status != 0) {
    g_net0.irq_count += 1;
  }
  net_process_tx_used();
  (void)net_process_rx_used();
}

static void net_irq_handler(unsigned irq, void *ctx) {
  uint32_t irq_status;
  (void)irq;
  (void)ctx;
  irq_status = net_mmio_read32(g_net0.mmio_base, VIRTIO_MMIO_INTERRUPT_STATUS);
  net_ack_interrupt_status(irq_status);
  net_service_queues("irq", irq_status);
}

static void net_build_arp_request(uint8_t *buf, uint32_t *out_len) {
  uint8_t *frame = buf + net_hdr_len();
  uint32_t i;

  memset(buf, 0, NET_BUFFER_CAP);
  for (i = 0; i < 6U; ++i) {
    frame[i] = 0xffU;
    frame[6U + i] = g_net0.mac[i];
  }
  frame[12] = 0x08U;
  frame[13] = 0x06U;
  frame[14] = 0x00U;
  frame[15] = 0x01U;
  frame[16] = 0x08U;
  frame[17] = 0x00U;
  frame[18] = 0x06U;
  frame[19] = 0x04U;
  frame[20] = 0x00U;
  frame[21] = 0x01U;
  for (i = 0; i < 6U; ++i) {
    frame[22U + i] = g_net0.mac[i];
  }
  frame[28] = 10U;
  frame[29] = 0U;
  frame[30] = 2U;
  frame[31] = 15U;
  memset(&frame[32], 0, 6);
  frame[38] = 10U;
  frame[39] = 0U;
  frame[40] = 2U;
  frame[41] = 2U;
  *out_len = 60U;
}

static int net_tx_frame(const uint8_t *frame, uint32_t len) {
  uint32_t hdr_len = net_hdr_len();
  uint32_t total = hdr_len + len;

  if (total > NET_BUFFER_CAP) {
    ++g_net0.tx_errors;
    return MYV_ERANGE;
  }
  memcpy(g_net_runtime.tx_page + hdr_len, frame, len);
  memset(g_net_runtime.tx_page, 0, hdr_len);
  g_net_runtime.txq.desc[0].len = total;
  g_net_runtime.txq.avail->ring[g_net_runtime.txq.avail->idx % NET_QUEUE_NUM] = 0;
  net_mmio_fence();
  g_net_runtime.txq.avail->idx += 1;
  net_mmio_fence();
  net_mmio_write32(g_net0.mmio_base, VIRTIO_MMIO_QUEUE_NOTIFY, NET_QUEUE_TX);
  g_net0.tx_packets += 1;
  g_net0.tx_bytes += len;
  return MYV_EOK;
}

static int net_has_rx_frame(void) {
  uint8_t *frame = g_net_runtime.last_rx_frame;

  if (frame == 0 || g_net_runtime.last_rx_len < 42U) {
    return 0;
  }
  if (!(frame[12] == 0x08U && frame[13] == 0x06U)) {
    return 0;
  }
  if (!(frame[20] == 0x00U && frame[21] == 0x02U)) {
    return 0;
  }
  if (!(frame[28] == 10U && frame[29] == 0U && frame[30] == 2U && frame[31] == 2U)) {
    return 0;
  }
  return 1;
}

static int net_run_selftest(void) {
  uint32_t len = 0;
  uint64_t spin;

  if (!g_net0.driver_ready) {
    return MYV_ESTATE;
  }
  ++g_net_runtime.selftest_attempts;
  net_build_arp_request(g_net_runtime.tx_page, &len);
  if (net_tx_frame(g_net_runtime.tx_page + net_hdr_len(), len) != MYV_EOK) {
    return MYV_EIO;
  }

  for (spin = 0; spin < NET_SELFTEST_SPIN; ++spin) {
    uint32_t irq_status = net_mmio_read32(g_net0.mmio_base, VIRTIO_MMIO_INTERRUPT_STATUS);
    if (irq_status != 0U) {
      net_ack_interrupt_status(irq_status);
      net_service_queues("poll", irq_status);
    } else {
      net_process_tx_used();
      (void)net_process_rx_used();
    }
    if (net_has_rx_frame()) {
      g_net0.selftest_ok = 1;
      ++g_net_runtime.selftest_successes;
      return MYV_EOK;
    }
  }
  ++g_net0.rx_errors;
  return MYV_EIO;
}

void net_init(void) {
  struct myv_device device;
  uint32_t version = 0;
  uint32_t slot = 0;
  uint32_t features;
  uint64_t base;
  int rc;

  memset(&g_net0, 0, sizeof(g_net0));
  memset(&device, 0, sizeof(device));
  memset(&g_net_runtime, 0, sizeof(g_net_runtime));
  g_registered_device = 0;
  net_copy(g_net0.last_irq_source, sizeof(g_net0.last_irq_source), "none");
  net_copy(g_net0.last_rx_summary, sizeof(g_net0.last_rx_summary), "none");

  base = net_probe_slot_base(&version, &slot);
  if (base == 0) {
    log_printf("net init: virtio-net not present on the current QEMU virt boot command line\n");
    return;
  }

  g_net0.present = 1;
  g_net0.transport_version = version;
  g_net0.slot_index = slot;
  g_net0.mmio_base = base;
  g_net0.irq_line = (uint64_t)slot + 1UL;
  net_copy(g_net0.ifname, sizeof(g_net0.ifname), "eth0");
  net_copy(g_net0.device_name, sizeof(g_net0.device_name), "virtio-net0");
  net_copy(g_net0.device_type, sizeof(g_net0.device_type), "virtio-net");

  features = net_read_device_features(base);
  g_net0.features_accepted = 0;
  if ((features & (1U << VIRTIO_NET_F_MAC)) != 0U) {
    g_net0.features_accepted |= (1U << VIRTIO_NET_F_MAC);
  }
  if ((features & (1U << VIRTIO_NET_F_STATUS)) != 0U) {
    g_net0.features_accepted |= (1U << VIRTIO_NET_F_STATUS);
  }

  net_mmio_write32(base, VIRTIO_MMIO_STATUS, 0);
  net_mmio_write32(base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
  net_mmio_write32(base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
  net_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
  net_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES, g_net0.features_accepted);

  rc = net_setup_queues(base);
  if (rc != MYV_EOK) {
    net_mmio_write32(base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_FAILED);
    error_log("net_init queue", rc);
    return;
  }

  net_read_mac(base, g_net0.mac);
  if ((g_net0.features_accepted & (1U << VIRTIO_NET_F_STATUS)) != 0U) {
    g_net0.link_up = (net_read_status_bits(base) & VIRTIO_NET_S_LINK_UP) != 0U;
  } else {
    g_net0.link_up = 1;
  }

  net_mmio_write32(base, VIRTIO_MMIO_STATUS,
                   VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_DRIVER_OK);
  g_net0.driver_ready = 1;

  net_copy(device.name, sizeof(device.name), g_net0.device_name);
  net_copy(device.class_name, sizeof(device.class_name), "net");
  net_copy(device.bus_name, sizeof(device.bus_name), "virtio-mmio");
  net_copy(device.driver_name, sizeof(device.driver_name), "virtio-net");
  device.class_id = DEV_CLASS_NET;
  device.state = DEV_STATE_READY;
  device.slot_index = slot;
  device.mmio_base = base;
  device.irq_line = g_net0.irq_line;
  if (devmgr_register(&device, &g_registered_device) != MYV_EOK) {
    g_net0.registered = 0;
    g_net0.present = 0;
    error_log("net_init register", MYV_ESTATE);
    return;
  }
  g_net0.registered = 1;

  rc = irq_register((unsigned)g_net0.irq_line, "virtio-net", net_irq_handler, 0);
  if (rc == MYV_EOK) {
    (void)irq_enable((unsigned)g_net0.irq_line);
  }

  log_printf("net init: device=%s if=%s slot=%lu mmio=0x%lx version=%lu irq=%lu mac=%lx:%lx:%lx:%lx:%lx:%lx accepted=0x%lx ready=yes\n",
             g_net0.device_name,
             g_net0.ifname,
             (uint64_t)g_net0.slot_index,
             g_net0.mmio_base,
             (uint64_t)g_net0.transport_version,
             g_net0.irq_line,
             (uint64_t)g_net0.mac[0],
             (uint64_t)g_net0.mac[1],
             (uint64_t)g_net0.mac[2],
             (uint64_t)g_net0.mac[3],
             (uint64_t)g_net0.mac[4],
             (uint64_t)g_net0.mac[5],
             (uint64_t)g_net0.features_accepted);
}

void net_print_info(void) {
  log_printf("network device info:\n");
  log_printf("  present=%s registered=%s driver_ready=%s link_up=%s selftest_ok=%s\n",
             g_net0.present ? "yes" : "no",
             g_net0.registered ? "yes" : "no",
             g_net0.driver_ready ? "yes" : "no",
             g_net0.link_up ? "yes" : "no",
             g_net0.selftest_ok ? "yes" : "no");
  log_printf("  name=%s ifname=%s type=%s\n",
             g_net0.present ? g_net0.device_name : "(none)",
             g_net0.present ? g_net0.ifname : "(none)",
             g_net0.present ? g_net0.device_type : "virtio-net");
  log_printf("  mac=%lx:%lx:%lx:%lx:%lx:%lx\n",
             (uint64_t)g_net0.mac[0],
             (uint64_t)g_net0.mac[1],
             (uint64_t)g_net0.mac[2],
             (uint64_t)g_net0.mac[3],
             (uint64_t)g_net0.mac[4],
             (uint64_t)g_net0.mac[5]);
  log_printf("  queue config: rxq=%lu txq=%lu features_accepted=0x%lx transport_version=%lu\n",
             (uint64_t)g_net0.rx_queue_size,
             (uint64_t)g_net0.tx_queue_size,
             (uint64_t)g_net0.features_accepted,
             (uint64_t)g_net0.transport_version);
  log_printf("  transport: bus=virtio-mmio slot=%lu mmio=0x%lx irq=%lu\n",
             (uint64_t)g_net0.slot_index,
             g_net0.mmio_base,
             g_net0.irq_line);
}

void net_print_status(void) {
  if (!g_net0.selftest_ok && g_net0.driver_ready) {
    (void)net_run_selftest();
  }
  log_printf("network statistics:\n");
  log_printf("  packets: tx=%lu rx=%lu bytes_tx=%lu bytes_rx=%lu\n",
             g_net0.tx_packets,
             g_net0.rx_packets,
             g_net0.tx_bytes,
             g_net0.rx_bytes);
  log_printf("  errors: tx=%lu rx=%lu selftest_ok=%s attempts=%lu successes=%lu\n",
             g_net0.tx_errors,
             g_net0.rx_errors,
             g_net0.selftest_ok ? "yes" : "no",
             (uint64_t)g_net_runtime.selftest_attempts,
             (uint64_t)g_net_runtime.selftest_successes);
  log_printf("  last interrupt: source=%s irq_line=%lu status=0x%lx irq_count=%lu\n",
             g_net0.last_irq_source,
             g_net0.irq_line,
             g_net0.last_irq_status,
             g_net0.irq_count);
  log_printf("  last rx summary=%s\n", g_net0.last_rx_summary);
}

const struct net_device_info *net_primary_info(void) {
  return &g_net0;
}





