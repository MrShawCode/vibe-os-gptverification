#include "block.h"
#include "error.h"
#include "log.h"
#include "mm.h"
#include "string.h"

#define VIRTIO_MMIO_FIRST_BASE 0x10001000UL
#define VIRTIO_MMIO_STEP 0x1000UL
#define VIRTIO_MMIO_SLOT_COUNT 8UL

#define VIRTIO_MAGIC_VALUE 0x74726976UL
#define VIRTIO_VERSION_1 1UL
#define VIRTIO_VERSION_2 2UL
#define VIRTIO_DEVICE_ID_BLOCK 2UL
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
#define VIRTIO_MMIO_QUEUE_DESC_LOW 0x080UL
#define VIRTIO_MMIO_QUEUE_DESC_HIGH 0x084UL
#define VIRTIO_MMIO_QUEUE_DRIVER_LOW 0x090UL
#define VIRTIO_MMIO_QUEUE_DRIVER_HIGH 0x094UL
#define VIRTIO_MMIO_QUEUE_DEVICE_LOW 0x0a0UL
#define VIRTIO_MMIO_QUEUE_DEVICE_HIGH 0x0a4UL
#define VIRTIO_MMIO_CONFIG_GENERATION 0x0fcUL
#define VIRTIO_MMIO_CONFIG 0x100UL

#define VIRTIO_STATUS_ACKNOWLEDGE 1UL
#define VIRTIO_STATUS_DRIVER 2UL
#define VIRTIO_STATUS_DRIVER_OK 4UL
#define VIRTIO_STATUS_FEATURES_OK 8UL
#define VIRTIO_STATUS_FAILED 128UL

#define VIRTIO_F_VERSION_1_MASK 1UL

#define VIRTQ_DESC_F_NEXT 1U
#define VIRTQ_DESC_F_WRITE 2U

#define VIRTIO_BLK_T_IN 0U
#define VIRTIO_BLK_T_OUT 1U
#define VIRTIO_BLK_S_OK 0U

#define BLK_QUEUE_NUM 8U
#define BLK_POLL_LIMIT 10000000UL


struct virtq_desc {
  uint64_t addr;
  uint32_t len;
  uint16_t flags;
  uint16_t next;
};

struct virtq_avail {
  uint16_t flags;
  uint16_t idx;
  uint16_t ring[BLK_QUEUE_NUM];
};

struct virtq_used_elem {
  uint32_t id;
  uint32_t len;
};

struct virtq_used {
  uint16_t flags;
  uint16_t idx;
  struct virtq_used_elem ring[BLK_QUEUE_NUM];
};

struct virtio_blk_req {
  uint32_t type;
  uint32_t reserved;
  uint64_t sector;
};

struct blk_runtime {
  struct virtq_desc *desc;
  struct virtq_avail *avail;
  struct virtq_used *used;
  struct virtio_blk_req *req;
  uint8_t *bounce;
  uint8_t *status;
  uint16_t used_idx;
};

static struct blk_info g_blk_info;
static struct blk_runtime g_blk_runtime;

static uint64_t align_up64(uint64_t value, uint64_t align) {
  return (value + align - 1) & ~(align - 1);
}

static void blk_mmio_fence(void) {
  __asm__ volatile("fence iorw, iorw" ::: "memory");
}

static uint32_t blk_mmio_read32(uint64_t base, uint64_t offset) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)(base + offset);
  return *reg;
}

static void blk_mmio_write32(uint64_t base, uint64_t offset, uint32_t value) {
  volatile uint32_t *reg = (volatile uint32_t *)(uintptr_t)(base + offset);
  *reg = value;
}

static void blk_mark_failed(int code) {
  g_blk_info.initialized = 0;
  g_blk_info.queue_ready = 0;
  g_blk_info.last_error = code;
  if (g_blk_info.mmio_base != 0) {
    blk_mmio_write32(g_blk_info.mmio_base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_FAILED);
  }
}

static uint64_t blk_probe_slot_base(uint32_t *out_version, uint32_t *out_slot) {
  uint32_t slot;

  for (slot = 0; slot < (uint32_t)VIRTIO_MMIO_SLOT_COUNT; ++slot) {
    uint64_t base = VIRTIO_MMIO_FIRST_BASE + (uint64_t)slot * VIRTIO_MMIO_STEP;
    uint32_t magic = blk_mmio_read32(base, VIRTIO_MMIO_MAGIC_VALUE);
    uint32_t version = blk_mmio_read32(base, VIRTIO_MMIO_VERSION);
    uint32_t device_id = blk_mmio_read32(base, VIRTIO_MMIO_DEVICE_ID);
    uint32_t vendor_id = blk_mmio_read32(base, VIRTIO_MMIO_VENDOR_ID);

    if (magic == VIRTIO_MAGIC_VALUE &&
        (version == VIRTIO_VERSION_1 || version == VIRTIO_VERSION_2) &&
        device_id == VIRTIO_DEVICE_ID_BLOCK &&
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

static uint64_t blk_read_capacity_sectors(uint64_t base) {
  uint32_t before;
  uint32_t after;
  uint32_t low;
  uint32_t high;

  do {
    before = blk_mmio_read32(base, VIRTIO_MMIO_CONFIG_GENERATION);
    low = blk_mmio_read32(base, VIRTIO_MMIO_CONFIG + 0x00UL);
    high = blk_mmio_read32(base, VIRTIO_MMIO_CONFIG + 0x04UL);
    after = blk_mmio_read32(base, VIRTIO_MMIO_CONFIG_GENERATION);
  } while (before != after);

  return ((uint64_t)high << 32) | (uint64_t)low;
}

static int blk_setup_modern_queue(uint64_t base) {
  uint64_t desc_pa = page_alloc();
  uint64_t avail_pa = page_alloc();
  uint64_t used_pa = page_alloc();
  uint64_t req_pa = page_alloc();
  uint32_t queue_max;

  if (desc_pa == 0 || avail_pa == 0 || used_pa == 0 || req_pa == 0) {
    return MYV_EIO;
  }

  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_SEL, 0);
  queue_max = blk_mmio_read32(base, VIRTIO_MMIO_QUEUE_NUM_MAX);
  if (queue_max < 3U) {
    return MYV_EIO;
  }

  g_blk_runtime.desc = (struct virtq_desc *)(uintptr_t)desc_pa;
  g_blk_runtime.avail = (struct virtq_avail *)(uintptr_t)avail_pa;
  g_blk_runtime.used = (struct virtq_used *)(uintptr_t)used_pa;
  g_blk_runtime.req = (struct virtio_blk_req *)(uintptr_t)req_pa;
  g_blk_runtime.bounce = (uint8_t *)(uintptr_t)(req_pa + 64UL);
  g_blk_runtime.status = (uint8_t *)(uintptr_t)(req_pa + 64UL + BLK_SECTOR_SIZE);
  g_blk_runtime.used_idx = 0;

  memset(g_blk_runtime.desc, 0, PAGE_SIZE);
  memset(g_blk_runtime.avail, 0, PAGE_SIZE);
  memset(g_blk_runtime.used, 0, PAGE_SIZE);
  memset((void *)(uintptr_t)req_pa, 0, PAGE_SIZE);

  g_blk_info.queue_size = BLK_QUEUE_NUM;

  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_NUM, BLK_QUEUE_NUM);
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DESC_LOW, (uint32_t)(desc_pa & 0xffffffffUL));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DESC_HIGH, (uint32_t)(desc_pa >> 32));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DRIVER_LOW, (uint32_t)(avail_pa & 0xffffffffUL));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DRIVER_HIGH, (uint32_t)(avail_pa >> 32));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DEVICE_LOW, (uint32_t)(used_pa & 0xffffffffUL));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_DEVICE_HIGH, (uint32_t)(used_pa >> 32));
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_READY, 1);

  if (blk_mmio_read32(base, VIRTIO_MMIO_QUEUE_READY) != 1U) {
    return MYV_EIO;
  }

  g_blk_info.queue_ready = 1;
  return MYV_EOK;
}

static int blk_setup_legacy_queue(uint64_t base) {
  uint64_t page0 = page_alloc();
  uint64_t page1 = page_alloc();
  uint64_t req_pa = page_alloc();
  uint64_t queue_pa;
  uint64_t avail_pa;
  uint64_t used_pa;
  uint32_t queue_max;

  if (page0 == 0 || page1 == 0 || req_pa == 0) {
    return MYV_EIO;
  }
  if (page0 > page1) {
    uint64_t tmp = page0;
    page0 = page1;
    page1 = tmp;
  }
  if (page1 != page0 + PAGE_SIZE) {
    return MYV_EIO;
  }

  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_SEL, 0);
  queue_max = blk_mmio_read32(base, VIRTIO_MMIO_QUEUE_NUM_MAX);
  if (queue_max < 3U) {
    return MYV_EIO;
  }

  queue_pa = page0;
  avail_pa = queue_pa + sizeof(struct virtq_desc) * BLK_QUEUE_NUM;
  used_pa = align_up64(avail_pa + 4UL + 2UL * BLK_QUEUE_NUM + 2UL, PAGE_SIZE);

  g_blk_runtime.desc = (struct virtq_desc *)(uintptr_t)queue_pa;
  g_blk_runtime.avail = (struct virtq_avail *)(uintptr_t)avail_pa;
  g_blk_runtime.used = (struct virtq_used *)(uintptr_t)used_pa;
  g_blk_runtime.req = (struct virtio_blk_req *)(uintptr_t)req_pa;
  g_blk_runtime.bounce = (uint8_t *)(uintptr_t)(req_pa + 64UL);
  g_blk_runtime.status = (uint8_t *)(uintptr_t)(req_pa + 64UL + BLK_SECTOR_SIZE);
  g_blk_runtime.used_idx = 0;

  memset((void *)(uintptr_t)queue_pa, 0, PAGE_SIZE * 2UL);
  memset((void *)(uintptr_t)req_pa, 0, PAGE_SIZE);

  g_blk_info.queue_size = BLK_QUEUE_NUM;

  blk_mmio_write32(base, VIRTIO_MMIO_GUEST_PAGE_SIZE, PAGE_SIZE);
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_NUM, BLK_QUEUE_NUM);
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_ALIGN, PAGE_SIZE);
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_PFN, (uint32_t)(queue_pa >> 12));

  if (blk_mmio_read32(base, VIRTIO_MMIO_QUEUE_PFN) != (uint32_t)(queue_pa >> 12)) {
    return MYV_EIO;
  }

  g_blk_info.queue_ready = 1;
  return MYV_EOK;
}

static int blk_setup_queue(uint64_t base) {
  if (g_blk_info.transport_version == VIRTIO_VERSION_2) {
    return blk_setup_modern_queue(base);
  }
  return blk_setup_legacy_queue(base);
}

static int blk_submit_request(uint32_t type, uint64_t sector, void *buffer) {
  uint64_t base = g_blk_info.mmio_base;
  uint16_t avail_idx;
  uint64_t spin;

  if (!g_blk_info.initialized || !g_blk_info.queue_ready) {
    g_blk_info.failed_ops += 1;
    g_blk_info.last_error = MYV_ESTATE;
    return MYV_ESTATE;
  }
  if (buffer == 0 || sector >= g_blk_info.capacity_sectors) {
    g_blk_info.failed_ops += 1;
    g_blk_info.last_error = MYV_ERANGE;
    return MYV_ERANGE;
  }

  if (type == VIRTIO_BLK_T_OUT) {
    memcpy(g_blk_runtime.bounce, buffer, BLK_SECTOR_SIZE);
  } else {
    memset(g_blk_runtime.bounce, 0, BLK_SECTOR_SIZE);
  }

  g_blk_runtime.req->type = type;
  g_blk_runtime.req->reserved = 0;
  g_blk_runtime.req->sector = sector;
  *g_blk_runtime.status = 0xffU;

  g_blk_runtime.desc[0].addr = (uint64_t)(uintptr_t)g_blk_runtime.req;
  g_blk_runtime.desc[0].len = sizeof(struct virtio_blk_req);
  g_blk_runtime.desc[0].flags = VIRTQ_DESC_F_NEXT;
  g_blk_runtime.desc[0].next = 1;

  g_blk_runtime.desc[1].addr = (uint64_t)(uintptr_t)g_blk_runtime.bounce;
  g_blk_runtime.desc[1].len = BLK_SECTOR_SIZE;
  g_blk_runtime.desc[1].flags = VIRTQ_DESC_F_NEXT | (type == VIRTIO_BLK_T_IN ? VIRTQ_DESC_F_WRITE : 0U);
  g_blk_runtime.desc[1].next = 2;

  g_blk_runtime.desc[2].addr = (uint64_t)(uintptr_t)g_blk_runtime.status;
  g_blk_runtime.desc[2].len = 1;
  g_blk_runtime.desc[2].flags = VIRTQ_DESC_F_WRITE;
  g_blk_runtime.desc[2].next = 0;

  avail_idx = g_blk_runtime.avail->idx;
  g_blk_runtime.avail->ring[avail_idx % BLK_QUEUE_NUM] = 0;
  blk_mmio_fence();
  g_blk_runtime.avail->idx = (uint16_t)(avail_idx + 1);
  blk_mmio_fence();
  blk_mmio_write32(base, VIRTIO_MMIO_QUEUE_NOTIFY, 0);

  for (spin = 0; spin < BLK_POLL_LIMIT; ++spin) {
    blk_mmio_fence();
    if (g_blk_runtime.used->idx != g_blk_runtime.used_idx) {
      uint32_t irq_status = blk_mmio_read32(base, VIRTIO_MMIO_INTERRUPT_STATUS);
      g_blk_runtime.used_idx = g_blk_runtime.used->idx;
      if (irq_status != 0) {
        blk_mmio_write32(base, VIRTIO_MMIO_INTERRUPT_ACK, irq_status);
      }
      if (*g_blk_runtime.status != VIRTIO_BLK_S_OK) {
        g_blk_info.failed_ops += 1;
        g_blk_info.last_error = MYV_EIO;
        return MYV_EIO;
      }
      if (type == VIRTIO_BLK_T_IN) {
        memcpy(buffer, g_blk_runtime.bounce, BLK_SECTOR_SIZE);
      }
      g_blk_info.last_error = MYV_EOK;
      return MYV_EOK;
    }
  }

  g_blk_info.failed_ops += 1;
  g_blk_info.last_error = MYV_EIO;
  return MYV_EIO;
}

void blk_init(void) {
  uint32_t version;
  uint32_t slot;
  uint64_t base;
  uint32_t features_high;
  int rc;

  memset(&g_blk_info, 0, sizeof(g_blk_info));
  memset(&g_blk_runtime, 0, sizeof(g_blk_runtime));
  g_blk_info.route_supported = 1;
  g_blk_info.last_error = MYV_EOK;

  base = blk_probe_slot_base(&version, &slot);
  if (base == 0) {
    g_blk_info.last_error = MYV_ENODEV;
    error_log("blk_init probe", MYV_ENODEV);
    return;
  }

  g_blk_info.mmio_base = base;
  g_blk_info.transport_version = version;
  g_blk_info.slot_index = slot;

  blk_mmio_write32(base, VIRTIO_MMIO_STATUS, 0);
  blk_mmio_write32(base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
  blk_mmio_write32(base, VIRTIO_MMIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

  if (version == VIRTIO_VERSION_2) {
    blk_mmio_write32(base, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 1);
    features_high = blk_mmio_read32(base, VIRTIO_MMIO_DEVICE_FEATURES);
    blk_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
    blk_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES, 0);
    blk_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
    blk_mmio_write32(base, VIRTIO_MMIO_DRIVER_FEATURES,
                     (features_high & VIRTIO_F_VERSION_1_MASK) != 0 ? VIRTIO_F_VERSION_1_MASK : 0);

    blk_mmio_write32(base, VIRTIO_MMIO_STATUS,
                     VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK);
    if ((blk_mmio_read32(base, VIRTIO_MMIO_STATUS) & VIRTIO_STATUS_FEATURES_OK) == 0) {
      blk_mark_failed(MYV_ESTATE);
      error_log("blk_init features", MYV_ESTATE);
      return;
    }
  }

  rc = blk_setup_queue(base);
  if (rc != MYV_EOK) {
    blk_mark_failed(rc);
    error_log("blk_init queue", rc);
    return;
  }

  blk_mmio_write32(base, VIRTIO_MMIO_STATUS,
                   VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
                       (version == VIRTIO_VERSION_2 ? VIRTIO_STATUS_FEATURES_OK : 0UL) |
                       VIRTIO_STATUS_DRIVER_OK);

  g_blk_info.capacity_sectors = blk_read_capacity_sectors(base);
  g_blk_info.capacity_bytes = g_blk_info.capacity_sectors * BLK_SECTOR_SIZE;
  g_blk_info.initialized = 1;
  g_blk_info.last_error = MYV_EOK;

  log_printf("blk init: route=virtio-blk slot=%lu mmio=0x%lx version=%lu queue=%lu capacity=%lu MiB sectors=%lu fixed-image-target=%lu MiB\n",
             (uint64_t)g_blk_info.slot_index,
             g_blk_info.mmio_base,
             (uint64_t)g_blk_info.transport_version,
             (uint64_t)g_blk_info.queue_size,
             g_blk_info.capacity_bytes / (1024UL * 1024UL),
             g_blk_info.capacity_sectors,
             (uint64_t)BLK_EXPECTED_DISK_MIB);
}

int blk_read_sector(uint64_t sector, void *buffer) {
  int rc = blk_submit_request(VIRTIO_BLK_T_IN, sector, buffer);

  if (rc == MYV_EOK) {
    g_blk_info.read_ops += 1;
  }
  return rc;
}

int blk_write_sector(uint64_t sector, const void *buffer) {
  int rc = blk_submit_request(VIRTIO_BLK_T_OUT, sector, (void *)buffer);

  if (rc == MYV_EOK) {
    g_blk_info.write_ops += 1;
  }
  return rc;
}

void blk_print_status(void) {
  log_printf("block device status:\n");
  log_printf("  route: virtio-blk only on QEMU riscv64 virt\n");
  log_printf("  initialized=%s queue_ready=%s slot=%lu mmio_base=0x%lx transport_version=%lu queue_size=%lu\n",
             g_blk_info.initialized ? "yes" : "no",
             g_blk_info.queue_ready ? "yes" : "no",
             (uint64_t)g_blk_info.slot_index,
             g_blk_info.mmio_base,
             (uint64_t)g_blk_info.transport_version,
             (uint64_t)g_blk_info.queue_size);
  log_printf("  fixed disk image: 64 MiB required by this project for later FAT32/root-layout/image tooling\n");
  log_printf("  capacity: %lu bytes (%lu MiB) sectors=%lu sector_size=%lu expected_sectors=%lu match=%s\n",
             g_blk_info.capacity_bytes,
             g_blk_info.capacity_bytes / (1024UL * 1024UL),
             g_blk_info.capacity_sectors,
             (uint64_t)BLK_SECTOR_SIZE,
             (uint64_t)BLK_EXPECTED_SECTORS,
             g_blk_info.capacity_sectors == BLK_EXPECTED_SECTORS ? "yes" : "no");
  log_printf("  layering: blk device -> FAT32 -> VFS -> user syscalls/loader\n");
  log_printf("  contract: this layer exposes sector I/O only and does not expose file semantics directly\n");
  log_printf("  cache policy: one-sector bounce buffer only, no persistent block cache yet\n");
  log_printf("  io stats: reads=%lu writes=%lu unsupported=%lu failed=%lu last_error=%lu (%s)\n",
             g_blk_info.read_ops,
             g_blk_info.write_ops,
             g_blk_info.unsupported_ops,
             g_blk_info.failed_ops,
             (uint64_t)g_blk_info.last_error,
             error_string(g_blk_info.last_error));
}

const struct blk_info *blk_get_info(void) {
  return &g_blk_info;
}
