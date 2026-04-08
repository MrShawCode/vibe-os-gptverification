#ifndef MYVIBEOS_FAT32_H
#define MYVIBEOS_FAT32_H

#include "types.h"

struct fat_info {
  int mounted;
  int required_layout_ok;
  int can_read_files;
  int last_error;
  uint32_t bytes_per_sector;
  uint32_t sectors_per_cluster;
  uint32_t reserved_sectors;
  uint32_t fat_count;
  uint32_t fat_size_sectors;
  uint32_t total_sectors;
  uint32_t root_cluster;
  uint32_t fat_begin_lba;
  uint32_t data_begin_lba;
  uint32_t cluster_count;
  uint32_t root_entries;
  uint32_t sample_file_size;
  char volume_label[12];
  char sample_path[16];
  char sample_preview[64];
};

void fat_init(void);
void fat_print_info(void);
const struct fat_info *fat_get_info(void);

#endif
