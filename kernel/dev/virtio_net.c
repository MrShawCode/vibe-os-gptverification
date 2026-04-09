#include "net.h"

#include "debug.h"
#include "csr.h"
#include "device.h"
#include "mm.h"
#include "error.h"
#include "irq.h"
#include "log.h"
#include "platform_virt.h"
#include "string.h"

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
#define NET_DEFAULT_GATEWAY_IP 0x0a000202UL
#define NET_IPV4_VERSION_IHL 0x45U
#define NET_ETHERTYPE_ARP 0x0806U
#define NET_ETHERTYPE_IPV4 0x0800U
#define NET_ARP_REQUEST 1U
#define NET_ARP_REPLY 2U
#define NET_ARP_HTYPE_ETHERNET 1U
#define NET_ARP_PTYPE_IPV4 0x0800U
#define NET_IPV4_PROTO_ICMP 1U
#define NET_ICMP_ECHO_REPLY 0U
#define NET_ICMP_ECHO_REQUEST 8U
#define NET_PING_IDENTIFIER 0x4d59U
#define NET_STACK_EVENT_CAP 32U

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

struct net_stack_state {
  uint8_t ipv4[4];
  uint8_t netmask[4];
  uint8_t gateway[4];
  uint8_t arp_ip[4];
  uint8_t arp_mac[6];
  uint8_t pending_ping_ip[4];
  uint16_t pending_ping_seq;
  uint16_t last_ipv4_id;
  int ipv4_configured;
  int arp_valid;
  int ping_waiting;
  int ping_reply_ready;
};

static struct net_device_info g_net0;
static struct myv_device *g_registered_device;
static struct net_runtime g_net_runtime;
static struct net_stack_state g_net_stack;

static void net_handle_rx_frame(const uint8_t *frame, uint32_t len);
static void net_service_queues(const char *source, uint32_t irq_status);
static int net_tx_frame(const uint8_t *frame, uint32_t len);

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

static void net_copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t len) {
  uint32_t i;
  for (i = 0; i < len; ++i) {
    dst[i] = src[i];
  }
}

static int net_bytes_equal(const uint8_t *a, const uint8_t *b, uint32_t len) {
  uint32_t i;
  for (i = 0; i < len; ++i) {
    if (a[i] != b[i]) {
      return 0;
    }
  }
  return 1;
}

static uint16_t net_read_be16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void net_write_be16(uint8_t *p, uint16_t value) {
  p[0] = (uint8_t)(value >> 8);
  p[1] = (uint8_t)(value & 0xffU);
}

static uint32_t net_ipv4_pack(const uint8_t ip[4]) {
  return ((uint32_t)ip[0] << 24) |
         ((uint32_t)ip[1] << 16) |
         ((uint32_t)ip[2] << 8) |
         (uint32_t)ip[3];
}

static void net_ipv4_unpack(uint32_t value, uint8_t ip[4]) {
  ip[0] = (uint8_t)(value >> 24);
  ip[1] = (uint8_t)(value >> 16);
  ip[2] = (uint8_t)(value >> 8);
  ip[3] = (uint8_t)(value & 0xffU);
}

static int net_parse_ipv4_text(const char *text, uint8_t out[4]) {
  uint32_t part = 0;
  uint32_t count = 0;
  size_t i = 0;

  while (1) {
    char ch = text[i];
    if (ch >= '0' && ch <= '9') {
      part = part * 10U + (uint32_t)(ch - '0');
      if (part > 255U) {
        return MYV_ERANGE;
      }
    } else if (ch == '.' || ch == '\0') {
      if (count >= 4U) {
        return MYV_ERANGE;
      }
      out[count++] = (uint8_t)part;
      part = 0;
      if (ch == '\0') {
        break;
      }
    } else {
      return MYV_EINVAL;
    }
    ++i;
  }
  return count == 4U ? MYV_EOK : MYV_EINVAL;
}

static uint16_t net_checksum16(const uint8_t *data, uint32_t len) {
  uint32_t sum = 0;
  uint32_t i;

  for (i = 0; i + 1 < len; i += 2U) {
    sum += ((uint32_t)data[i] << 8) | (uint32_t)data[i + 1U];
  }
  if ((len & 1U) != 0U) {
    sum += (uint32_t)data[len - 1U] << 8;
  }
  while ((sum >> 16) != 0U) {
    sum = (sum & 0xffffU) + (sum >> 16);
  }
  return (uint16_t)(~sum & 0xffffU);
}

static void net_set_stack_event(const char *event) {
  net_copy(g_net0.last_stack_event, sizeof(g_net0.last_stack_event), event);
}

static void net_format_ipv4(char *dst, size_t cap, const uint8_t ip[4]) {
  char digits[4];
  size_t pos = 0;
  uint32_t idx;

  if (cap == 0) {
    return;
  }
  for (idx = 0; idx < 4U; ++idx) {
    uint32_t value = ip[idx];
    uint32_t digit_count = 0;
    if (idx != 0U && pos + 1U < cap) {
      dst[pos++] = '.';
    }
    if (value == 0U) {
      if (pos + 1U < cap) {
        dst[pos++] = '0';
      }
      continue;
    }
    while (value != 0U && digit_count < sizeof(digits)) {
      digits[digit_count++] = (char)('0' + (value % 10U));
      value /= 10U;
    }
    while (digit_count != 0U && pos + 1U < cap) {
      dst[pos++] = digits[--digit_count];
    }
  }
  dst[pos] = '\0';
}

static uint64_t net_probe_slot_base(uint32_t *out_version, uint32_t *out_slot) {
  uint32_t slot;

  for (slot = 0; slot < (uint32_t)QEMU_VIRT_VIRTIO_MMIO_SLOT_COUNT; ++slot) {
    uint64_t base = qemu_virt_virtio_slot_base(slot);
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
      net_handle_rx_frame(frame, g_net_runtime.last_rx_len);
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

static void net_build_eth_header(uint8_t *frame, const uint8_t dst[6], const uint8_t src[6], uint16_t ethertype) {
  net_copy_bytes(frame, dst, 6U);
  net_copy_bytes(frame + 6U, src, 6U);
  net_write_be16(frame + 12U, ethertype);
}

static int net_poll_once(void) {
  uint32_t irq_status = net_mmio_read32(g_net0.mmio_base, VIRTIO_MMIO_INTERRUPT_STATUS);
  if (irq_status != 0U) {
    net_ack_interrupt_status(irq_status);
    net_service_queues("poll", irq_status);
    return 1;
  }
  net_process_tx_used();
  return net_process_rx_used();
}

static int net_wait_until(int (*predicate)(void), uint64_t spin_limit) {
  uint64_t spin;
  for (spin = 0; spin < spin_limit; ++spin) {
    (void)net_poll_once();
    if (predicate()) {
      return MYV_EOK;
    }
  }
  return MYV_EIO;
}

static int net_arp_cache_matches(const uint8_t ip[4]) {
  return g_net_stack.arp_valid && net_bytes_equal(g_net_stack.arp_ip, ip, 4U);
}

static int net_ping_reply_ready(void) {
  return g_net_stack.ping_reply_ready;
}

static int net_arp_resolved_for_pending(void) {
  return net_arp_cache_matches(g_net_stack.pending_ping_ip);
}

static int net_target_is_local(const uint8_t target[4]) {
  uint32_t target_bits;
  uint32_t local_bits;
  uint32_t mask_bits;

  if (!g_net_stack.ipv4_configured) {
    return 0;
  }
  target_bits = net_ipv4_pack(target);
  local_bits = net_ipv4_pack(g_net_stack.ipv4);
  mask_bits = net_ipv4_pack(g_net_stack.netmask);
  return (target_bits & mask_bits) == (local_bits & mask_bits);
}

static void net_build_arp_frame(uint8_t *frame,
                                uint16_t oper,
                                const uint8_t dst_mac[6],
                                const uint8_t target_mac[6],
                                const uint8_t sender_ip[4],
                                const uint8_t target_ip[4]) {
  net_build_eth_header(frame, dst_mac, g_net0.mac, NET_ETHERTYPE_ARP);
  net_write_be16(frame + 14U, NET_ARP_HTYPE_ETHERNET);
  net_write_be16(frame + 16U, NET_ARP_PTYPE_IPV4);
  frame[18] = 6U;
  frame[19] = 4U;
  net_write_be16(frame + 20U, oper);
  net_copy_bytes(frame + 22U, g_net0.mac, 6U);
  net_copy_bytes(frame + 28U, sender_ip, 4U);
  net_copy_bytes(frame + 32U, target_mac, 6U);
  net_copy_bytes(frame + 38U, target_ip, 4U);
}

static int net_send_arp_request(const uint8_t target_ip[4]) {
  uint8_t broadcast_mac[6] = {0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU};
  uint8_t empty_mac[6] = {0, 0, 0, 0, 0, 0};
  uint8_t frame[60];

  memset(frame, 0, sizeof(frame));
  net_build_arp_frame(frame, NET_ARP_REQUEST, broadcast_mac, empty_mac, g_net_stack.ipv4, target_ip);
  g_net0.arp_requests += 1;
  net_set_stack_event("arp-request-sent");
  return net_tx_frame(frame, (uint32_t)sizeof(frame));
}

static int net_send_ipv4_icmp_echo(const uint8_t target_ip[4], const uint8_t target_mac[6], uint16_t seq) {
  uint8_t frame[64];
  uint8_t *ipv4 = frame + 14U;
  uint8_t *icmp = ipv4 + 20U;
  uint16_t total_len = 28U;

  memset(frame, 0, sizeof(frame));
  net_build_eth_header(frame, target_mac, g_net0.mac, NET_ETHERTYPE_IPV4);
  ipv4[0] = NET_IPV4_VERSION_IHL;
  ipv4[1] = 0U;
  net_write_be16(ipv4 + 2U, total_len);
  g_net_stack.last_ipv4_id += 1U;
  net_write_be16(ipv4 + 4U, g_net_stack.last_ipv4_id);
  net_write_be16(ipv4 + 6U, 0U);
  ipv4[8] = 64U;
  ipv4[9] = NET_IPV4_PROTO_ICMP;
  net_copy_bytes(ipv4 + 12U, g_net_stack.ipv4, 4U);
  net_copy_bytes(ipv4 + 16U, target_ip, 4U);
  net_write_be16(ipv4 + 10U, 0U);
  net_write_be16(ipv4 + 10U, net_checksum16(ipv4, 20U));

  icmp[0] = NET_ICMP_ECHO_REQUEST;
  icmp[1] = 0U;
  net_write_be16(icmp + 2U, 0U);
  net_write_be16(icmp + 4U, NET_PING_IDENTIFIER);
  net_write_be16(icmp + 6U, seq);
  net_write_be16(icmp + 2U, net_checksum16(icmp, 8U));

  g_net0.icmp_echo_tx += 1;
  g_net0.last_ping_seq = seq;
  g_net0.last_ping_ok = 0;
  net_set_stack_event("icmp-echo-sent");
  return net_tx_frame(frame, 14U + total_len);
}

static void net_handle_arp_frame(const uint8_t *frame, uint32_t len) {
  uint16_t oper;
  const uint8_t *sender_mac;
  const uint8_t *sender_ip;
  const uint8_t *target_ip;

  if (len < 42U) {
    return;
  }
  if (net_read_be16(frame + 14U) != NET_ARP_HTYPE_ETHERNET ||
      net_read_be16(frame + 16U) != NET_ARP_PTYPE_IPV4 ||
      frame[18] != 6U || frame[19] != 4U) {
    return;
  }
  oper = net_read_be16(frame + 20U);
  sender_mac = frame + 22U;
  sender_ip = frame + 28U;
  target_ip = frame + 38U;

  if (oper == NET_ARP_REPLY) {
    g_net0.arp_replies += 1;
    net_copy_bytes(g_net_stack.arp_ip, sender_ip, 4U);
    net_copy_bytes(g_net_stack.arp_mac, sender_mac, 6U);
    net_copy_bytes(g_net0.arp_mac, sender_mac, 6U);
    g_net_stack.arp_valid = 1;
    g_net0.arp_valid = 1;
    net_set_stack_event("arp-reply");
  } else if (oper == NET_ARP_REQUEST &&
             g_net_stack.ipv4_configured &&
             net_bytes_equal(target_ip, g_net_stack.ipv4, 4U)) {
    uint8_t reply[60];
    memset(reply, 0, sizeof(reply));
    net_build_arp_frame(reply, NET_ARP_REPLY, sender_mac, sender_mac, g_net_stack.ipv4, sender_ip);
    (void)net_tx_frame(reply, (uint32_t)sizeof(reply));
    net_set_stack_event("arp-reply-sent");
  }
}

static void net_handle_ipv4_frame(const uint8_t *frame, uint32_t len) {
  const uint8_t *ipv4 = frame + 14U;
  const uint8_t *icmp;
  uint32_t ihl;
  uint16_t total_len;
  uint16_t ident;
  uint16_t seq;

  if (len < 34U || !g_net_stack.ipv4_configured) {
    return;
  }
  if ((ipv4[0] >> 4) != 4U || ipv4[9] != NET_IPV4_PROTO_ICMP) {
    return;
  }
  ihl = (uint32_t)(ipv4[0] & 0x0fU) * 4U;
  total_len = net_read_be16(ipv4 + 2U);
  if (ihl < 20U || len < 14U + total_len || total_len < ihl + 8U) {
    return;
  }
  if (!net_bytes_equal(ipv4 + 16U, g_net_stack.ipv4, 4U)) {
    return;
  }
  icmp = ipv4 + ihl;
  ident = net_read_be16(icmp + 4U);
  seq = net_read_be16(icmp + 6U);
  if (icmp[0] == NET_ICMP_ECHO_REPLY &&
      ident == NET_PING_IDENTIFIER &&
      g_net_stack.ping_waiting &&
      net_bytes_equal(ipv4 + 12U, g_net_stack.pending_ping_ip, 4U)) {
    g_net0.icmp_echo_rx += 1;
    g_net_stack.ping_waiting = 0;
    g_net_stack.ping_reply_ready = 1;
    g_net0.last_ping_ok = 1;
    g_net0.last_ping_seq = seq;
    net_format_ipv4(g_net0.last_ping_target, sizeof(g_net0.last_ping_target), ipv4 + 12U);
    net_set_stack_event("icmp-echo-reply");
  }
}

static void net_handle_rx_frame(const uint8_t *frame, uint32_t len) {
  uint16_t ethertype;

  if (len < 14U) {
    return;
  }
  ethertype = net_read_be16(frame + 12U);
  if (ethertype == NET_ETHERTYPE_ARP) {
    net_handle_arp_frame(frame, len);
  } else if (ethertype == NET_ETHERTYPE_IPV4) {
    net_handle_ipv4_frame(frame, len);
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
  memset(&g_net_stack, 0, sizeof(g_net_stack));
  g_registered_device = 0;
  net_copy(g_net0.last_irq_source, sizeof(g_net0.last_irq_source), "none");
  net_copy(g_net0.last_rx_summary, sizeof(g_net0.last_rx_summary), "none");
  net_copy(g_net0.last_stack_event, sizeof(g_net0.last_stack_event), "idle");
  net_copy(g_net0.last_ping_target, sizeof(g_net0.last_ping_target), "none");
  net_ipv4_unpack(NET_DEFAULT_GATEWAY_IP, g_net_stack.gateway);
  net_copy_bytes(g_net0.gateway, g_net_stack.gateway, 4U);

  base = net_probe_slot_base(&version, &slot);
  if (base == 0) {
    log_printf("net init: virtio-net not present on the current QEMU virt boot command line\n");
    return;
  }

  g_net0.present = 1;
  g_net0.transport_version = version;
  g_net0.slot_index = slot;
  g_net0.mmio_base = base;
  g_net0.irq_line = qemu_virt_virtio_irq_line(slot);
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
  log_printf("  ipv4 config: configured=%s addr=%lu.%lu.%lu.%lu netmask=%lu.%lu.%lu.%lu gateway=%lu.%lu.%lu.%lu\n",
             g_net_stack.ipv4_configured ? "yes" : "no",
             (uint64_t)g_net_stack.ipv4[0], (uint64_t)g_net_stack.ipv4[1],
             (uint64_t)g_net_stack.ipv4[2], (uint64_t)g_net_stack.ipv4[3],
             (uint64_t)g_net_stack.netmask[0], (uint64_t)g_net_stack.netmask[1],
             (uint64_t)g_net_stack.netmask[2], (uint64_t)g_net_stack.netmask[3],
             (uint64_t)g_net_stack.gateway[0], (uint64_t)g_net_stack.gateway[1],
             (uint64_t)g_net_stack.gateway[2], (uint64_t)g_net_stack.gateway[3]);
  log_printf("  arp cache: valid=%s ip=%lu.%lu.%lu.%lu mac=%lx:%lx:%lx:%lx:%lx:%lx\n",
             g_net_stack.arp_valid ? "yes" : "no",
             (uint64_t)g_net_stack.arp_ip[0], (uint64_t)g_net_stack.arp_ip[1],
             (uint64_t)g_net_stack.arp_ip[2], (uint64_t)g_net_stack.arp_ip[3],
             (uint64_t)g_net_stack.arp_mac[0], (uint64_t)g_net_stack.arp_mac[1],
             (uint64_t)g_net_stack.arp_mac[2], (uint64_t)g_net_stack.arp_mac[3],
             (uint64_t)g_net_stack.arp_mac[4], (uint64_t)g_net_stack.arp_mac[5]);
  log_printf("  transport: bus=virtio-mmio slot=%lu mmio=0x%lx irq=%lu\n",
             (uint64_t)g_net0.slot_index,
             g_net0.mmio_base,
             g_net0.irq_line);
  log_printf("  stack: last_event=%s last_ping_target=%s last_ping_ok=%s\n",
             g_net0.last_stack_event,
             g_net0.last_ping_target,
             g_net0.last_ping_ok ? "yes" : "no");
}

void net_print_status(void) {
  if (!g_net0.selftest_ok && g_net0.driver_ready &&
      !g_net_stack.ipv4_configured && g_net0.icmp_echo_tx == 0) {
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
  log_printf("  protocol: arp_requests=%lu arp_replies=%lu icmp_tx=%lu icmp_rx=%lu last_event=%s\n",
             g_net0.arp_requests,
             g_net0.arp_replies,
             g_net0.icmp_echo_tx,
             g_net0.icmp_echo_rx,
             g_net0.last_stack_event);
  log_printf("  last ping: target=%s seq=%lu ok=%s\n",
             g_net0.last_ping_target,
             g_net0.last_ping_seq,
             g_net0.last_ping_ok ? "yes" : "no");
}

void net_print_diag(void) {
  log_printf("network diagnostic summary:\n");
  net_print_info();
  net_print_status();
  log_printf("  fault summary: last_event=%s last_irq=0x%lx tx_errors=%lu rx_errors=%lu\n",
             g_net0.last_stack_event,
             g_net0.last_irq_status,
             g_net0.tx_errors,
             g_net0.rx_errors);
  log_printf("  boundary: driver owns virtqueue/MMIO/IRQ, stack owns ARP/IPv4/ICMP state, user space reaches it only via shell/syscalls\n");
}

void net_print_future(void) {
  log_printf("network future plan:\n");
  log_printf("  TCP: needs connection state tables, retransmit timers, sequence-space bookkeeping, and socket-like endpoints\n");
  log_printf("  DHCP: needs lease state, option parsing, timer wheel integration, and interface reconfiguration hooks\n");
  log_printf("  DNS: needs UDP request/reply path, resolver cache, retry policy, and user-facing name lookup abstraction\n");
  log_printf("  multi-NIC: replace global net0 state with per-interface objects, routing choice, and per-queue diagnostics\n");
  log_printf("  loopback: add a software-only iface that shares packet buffers and diagnostics with the same stack entry points\n");
  log_printf("  packet buffers: graduate from one tx page + rx pages to owned packet buffers with lifecycle/accounting metadata\n");
  log_printf("  fault model: add structured last_fault stage/code/detail fields so diagnostics do not depend only on log text\n");
}

int net_configure_ipv4(const char *ifname, const char *ipv4, const char *netmask) {
  uint8_t ip_bytes[4];
  uint8_t mask_bytes[4];
  int rc;

  if (!g_net0.driver_ready) {
    return MYV_ESTATE;
  }
  if (ifname == 0 || strcmp(ifname, g_net0.ifname) != 0) {
    return MYV_ENODEV;
  }
  rc = net_parse_ipv4_text(ipv4, ip_bytes);
  if (rc != MYV_EOK) {
    return rc;
  }
  rc = net_parse_ipv4_text(netmask, mask_bytes);
  if (rc != MYV_EOK) {
    return rc;
  }

  net_copy_bytes(g_net_stack.ipv4, ip_bytes, 4U);
  net_copy_bytes(g_net_stack.netmask, mask_bytes, 4U);
  net_copy_bytes(g_net0.ipv4, ip_bytes, 4U);
  net_copy_bytes(g_net0.netmask, mask_bytes, 4U);
  net_copy_bytes(g_net0.gateway, g_net_stack.gateway, 4U);
  g_net_stack.ipv4_configured = 1;
  g_net0.ipv4_configured = 1;
  g_net_stack.arp_valid = 0;
  g_net0.arp_valid = 0;
  net_set_stack_event("ip-configured");

  log_printf("ipconfig: if=%s mac=%lx:%lx:%lx:%lx:%lx:%lx ip=%lu.%lu.%lu.%lu mask=%lu.%lu.%lu.%lu link=%s gateway=%lu.%lu.%lu.%lu\n",
             g_net0.ifname,
             (uint64_t)g_net0.mac[0], (uint64_t)g_net0.mac[1], (uint64_t)g_net0.mac[2],
             (uint64_t)g_net0.mac[3], (uint64_t)g_net0.mac[4], (uint64_t)g_net0.mac[5],
             (uint64_t)g_net_stack.ipv4[0], (uint64_t)g_net_stack.ipv4[1],
             (uint64_t)g_net_stack.ipv4[2], (uint64_t)g_net_stack.ipv4[3],
             (uint64_t)g_net_stack.netmask[0], (uint64_t)g_net_stack.netmask[1],
             (uint64_t)g_net_stack.netmask[2], (uint64_t)g_net_stack.netmask[3],
             g_net0.link_up ? "up" : "down",
             (uint64_t)g_net_stack.gateway[0], (uint64_t)g_net_stack.gateway[1],
             (uint64_t)g_net_stack.gateway[2], (uint64_t)g_net_stack.gateway[3]);
  return MYV_EOK;
}

int net_ping(const char *dest_ipv4, uint32_t count) {
  uint8_t target[4];
  uint8_t next_hop[4];
  uint16_t seq;
  uint32_t sent = 0;
  uint32_t received = 0;
  int rc;

  if (!g_net0.driver_ready || !g_net_stack.ipv4_configured) {
    return MYV_ESTATE;
  }
  rc = net_parse_ipv4_text(dest_ipv4, target);
  if (rc != MYV_EOK) {
    return rc;
  }
  if (count == 0U) {
    return MYV_EINVAL;
  }

  if (net_target_is_local(target)) {
    net_copy_bytes(next_hop, target, 4U);
  } else {
    net_copy_bytes(next_hop, g_net_stack.gateway, 4U);
  }

  net_format_ipv4(g_net0.last_ping_target, sizeof(g_net0.last_ping_target), target);
  net_copy_bytes(g_net_stack.pending_ping_ip, target, 4U);
  g_net0.last_ping_ok = 0;

  if (!net_arp_cache_matches(next_hop)) {
    net_copy_bytes(g_net_stack.pending_ping_ip, next_hop, 4U);
    rc = net_send_arp_request(next_hop);
    if (rc != MYV_EOK) {
      return rc;
    }
    rc = net_wait_until(net_arp_resolved_for_pending, NET_SELFTEST_SPIN);
    if (rc != MYV_EOK) {
      net_set_stack_event("arp-timeout");
      log_printf("ping: arp resolve failed for %s\n", dest_ipv4);
      return rc;
    }
  }

  for (seq = 1U; seq <= count; ++seq) {
    g_net_stack.ping_reply_ready = 0;
    g_net_stack.ping_waiting = 1;
    net_copy_bytes(g_net_stack.pending_ping_ip, target, 4U);
    rc = net_send_ipv4_icmp_echo(target, g_net_stack.arp_mac, seq);
    if (rc != MYV_EOK) {
      g_net_stack.ping_waiting = 0;
      break;
    }
    sent += 1U;
    rc = net_wait_until(net_ping_reply_ready, NET_SELFTEST_SPIN);
    if (rc == MYV_EOK) {
      received += 1U;
      log_printf("ping: reply from %s seq=%lu ttl=64\n", dest_ipv4, (uint64_t)seq);
    } else {
      g_net_stack.ping_waiting = 0;
      net_set_stack_event("icmp-timeout");
      log_printf("ping: timeout waiting for %s seq=%lu\n", dest_ipv4, (uint64_t)seq);
    }
  }

  g_net0.last_ping_ok = sent != 0U && sent == received;
  log_printf("ping summary: target=%s sent=%lu received=%lu arp_ok=%s icmp_rx=%lu driver_packets_tx=%lu driver_packets_rx=%lu\n",
             dest_ipv4,
             (uint64_t)sent,
             (uint64_t)received,
             g_net_stack.arp_valid ? "yes" : "no",
             g_net0.icmp_echo_rx,
             g_net0.tx_packets,
             g_net0.rx_packets);
  return received != 0U ? MYV_EOK : MYV_EIO;
}

const struct net_device_info *net_primary_info(void) {
  return &g_net0;
}





