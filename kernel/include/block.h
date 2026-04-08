#ifndef MYVIBEOS_BLOCK_H
#define MYVIBEOS_BLOCK_H

#include "types.h"

#define BLK_SECTOR_SIZE 512UL
#define BLK_EXPECTED_DISK_MIB 64UL
#define BLK_EXPECTED_DISK_BYTES (BLK_EXPECTED_DISK_MIB * 1024UL * 1024UL)
#define BLK_EXPECTED_SECTORS (BLK_EXPECTED_DISK_BYTES / BLK_SECTOR_SIZE)

struct blk_info {
  int initialized;
  int route_supported;
  int queue_ready;
  uint32_t transport_version;
  uint32_t queue_size;
  uint32_t slot_index;
  uint64_t mmio_base;
  uint64_t capacity_bytes;
  uint64_t capacity_sectors;
  uint64_t read_ops;
  uint64_t write_ops;
  uint64_t failed_ops;
  uint64_t unsupported_ops;
  int last_error;
};

void blk_init(void);
int blk_read_sector(uint64_t sector, void *buffer);
int blk_write_sector(uint64_t sector, const void *buffer);
void blk_print_status(void);
const struct blk_info *blk_get_info(void);

#endif
