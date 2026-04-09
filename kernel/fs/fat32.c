#include "fat32.h"

#include "block.h"
#include "error.h"
#include "log.h"
#include "string.h"

#define FAT_ATTR_DIRECTORY 0x10U
#define FAT_ATTR_LONG_NAME 0x0fU
#define FAT_CLUSTER_END 0x0ffffff8UL
#define FAT_INVALID_CLUSTER 0xffffffffUL
#define FAT_SECTOR_SIZE 512UL

struct fat_dirent_view {
  char name[13];
  uint8_t attr;
  uint32_t first_cluster;
  uint32_t size;
};

static struct fat_info g_fat_info;
static uint8_t g_fat_sector[FAT_SECTOR_SIZE];
static uint8_t g_fat_cluster[FAT_SECTOR_SIZE * 2UL];

static uint16_t rd16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static int ascii_upper(int ch) {
  if (ch >= 'a' && ch <= 'z') {
    return ch - 'a' + 'A';
  }
  return ch;
}

static int ascii_lower(int ch) {
  if (ch >= 'A' && ch <= 'Z') {
    return ch - 'A' + 'a';
  }
  return ch;
}

static void copy_cstr(char *dst, size_t cap, const char *src) {
  size_t i = 0;

  while (i + 1 < cap && src[i] != '\0') {
    dst[i] = src[i];
    ++i;
  }
  if (cap != 0) {
    dst[i] = '\0';
  }
}

static void fat_set_error(int rc) {
  g_fat_info.mounted = 0;
  g_fat_info.required_layout_ok = 0;
  g_fat_info.can_read_files = 0;
  g_fat_info.last_error = rc;
}

static uint32_t fat_cluster_to_lba(uint32_t cluster) {
  return g_fat_info.data_begin_lba +
         (cluster - 2U) * g_fat_info.sectors_per_cluster;
}

static int fat_read_lba(uint32_t lba, void *buffer) {
  return blk_read_sector((uint64_t)lba, buffer);
}

static int fat_read_cluster(uint32_t cluster, uint8_t *buffer) {
  uint32_t i;

  if (cluster < 2U || cluster >= g_fat_info.cluster_count + 2U) {
    return MYV_ERANGE;
  }
  for (i = 0; i < g_fat_info.sectors_per_cluster; ++i) {
    int rc = fat_read_lba(fat_cluster_to_lba(cluster) + i,
                          buffer + (size_t)i * g_fat_info.bytes_per_sector);
    if (rc != MYV_EOK) {
      return rc;
    }
  }
  return MYV_EOK;
}

static uint32_t fat_next_cluster(uint32_t cluster, int *out_rc) {
  uint32_t fat_offset = cluster * 4U;
  uint32_t fat_sector = g_fat_info.fat_begin_lba + fat_offset / g_fat_info.bytes_per_sector;
  uint32_t entry_offset = fat_offset % g_fat_info.bytes_per_sector;
  uint32_t next;
  int rc = fat_read_lba(fat_sector, g_fat_sector);

  if (rc != MYV_EOK) {
    *out_rc = rc;
    return FAT_INVALID_CLUSTER;
  }
  next = rd32(&g_fat_sector[entry_offset]) & 0x0fffffffUL;
  *out_rc = MYV_EOK;
  return next;
}

static void fat_format_short_name(const uint8_t *entry, char *out) {
  size_t pos = 0;
  int i;

  for (i = 0; i < 8; ++i) {
    uint8_t ch = entry[i];
    if (ch == ' ') {
      break;
    }
    out[pos++] = (char)ascii_lower((int)ch);
  }
  if (entry[8] != ' ') {
    out[pos++] = '.';
    for (i = 8; i < 11; ++i) {
      uint8_t ch = entry[i];
      if (ch == ' ') {
        break;
      }
      out[pos++] = (char)ascii_lower((int)ch);
    }
  }
  out[pos] = '\0';
}

static int fat_parse_dirent(const uint8_t *entry, struct fat_dirent_view *out) {
  uint8_t first = entry[0];
  uint8_t attr = entry[11];

  if (first == 0x00U) {
    return 0;
  }
  if (first == 0xe5U || attr == FAT_ATTR_LONG_NAME) {
    return -1;
  }

  fat_format_short_name(entry, out->name);
  out->attr = attr;
  out->first_cluster = ((uint32_t)rd16(&entry[20]) << 16) | (uint32_t)rd16(&entry[26]);
  out->size = rd32(&entry[28]);
  return 1;
}

static int fat_name_equals(const char *path_part, const char *entry_name) {
  size_t i = 0;

  while (path_part[i] != '\0' && entry_name[i] != '\0') {
    if (ascii_upper((int)path_part[i]) != ascii_upper((int)entry_name[i])) {
      return 0;
    }
    ++i;
  }
  return path_part[i] == '\0' && entry_name[i] == '\0';
}

static const char *fat_next_component(const char *path, char *component, size_t cap) {
  size_t len = 0;

  while (*path == '/') {
    ++path;
  }
  if (*path == '\0') {
    component[0] = '\0';
    return path;
  }
  while (*path != '\0' && *path != '/') {
    if (len + 1 >= cap) {
      return 0;
    }
    component[len++] = *path++;
  }
  component[len] = '\0';
  while (*path == '/') {
    ++path;
  }
  return path;
}

static void fat_build_child_path(const char *dir_path, const char *name, char *out, size_t cap) {
  size_t pos = 0;
  size_t i = 0;

  if (cap == 0) {
    return;
  }
  if (strcmp(dir_path, "/") == 0) {
    out[pos++] = '/';
  } else {
    while (dir_path[i] != '\0' && pos + 1 < cap) {
      out[pos++] = dir_path[i++];
    }
    if (pos + 1 < cap) {
      out[pos++] = '/';
    }
  }
  i = 0;
  while (name[i] != '\0' && pos + 1 < cap) {
    out[pos++] = name[i++];
  }
  out[pos] = '\0';
}

static int fat_lookup_in_directory(uint32_t dir_cluster, const char *name, struct fat_dirent_view *out) {
  uint32_t current = dir_cluster;
  int rc = MYV_EOK;

  while (current >= 2U && current < FAT_CLUSTER_END) {
    size_t offset;
    rc = fat_read_cluster(current, g_fat_cluster);
    if (rc != MYV_EOK) {
      return rc;
    }
    for (offset = 0; offset < (size_t)g_fat_info.bytes_per_sector * g_fat_info.sectors_per_cluster; offset += 32U) {
      int parsed = fat_parse_dirent(&g_fat_cluster[offset], out);
      if (parsed == 0) {
        return MYV_ENODEV;
      }
      if (parsed < 0) {
        continue;
      }
      if (fat_name_equals(name, out->name)) {
        return MYV_EOK;
      }
    }
    current = fat_next_cluster(current, &rc);
    if (rc != MYV_EOK) {
      return rc;
    }
  }
  return MYV_ENODEV;
}

static int fat_resolve_path_view(const char *path, struct fat_dirent_view *out) {
  const char *cursor = path;
  uint32_t dir_cluster = g_fat_info.root_cluster;
  char component[16];
  struct fat_dirent_view current;

  if (path == 0 || path[0] != '/') {
    return MYV_EINVAL;
  }
  cursor = fat_next_component(cursor, component, sizeof(component));
  if (cursor == 0) {
    return MYV_EINVAL;
  }
  if (component[0] == '\0') {
    memset(&current, 0, sizeof(current));
    current.name[0] = '/';
    current.name[1] = '\0';
    current.attr = FAT_ATTR_DIRECTORY;
    current.first_cluster = g_fat_info.root_cluster;
    *out = current;
    return MYV_EOK;
  }

  for (;;) {
    int rc = fat_lookup_in_directory(dir_cluster, component, &current);
    if (rc != MYV_EOK) {
      return rc;
    }
    if (*cursor == '\0') {
      *out = current;
      return MYV_EOK;
    }
    if ((current.attr & FAT_ATTR_DIRECTORY) == 0 || current.first_cluster < 2U) {
      return MYV_ESTATE;
    }
    dir_cluster = current.first_cluster;
    cursor = fat_next_component(cursor, component, sizeof(component));
    if (cursor == 0) {
      return MYV_EINVAL;
    }
  }
}

static int fat_read_file_internal(const char *path, char *buffer, uint32_t capacity, uint32_t *out_size) {
  struct fat_dirent_view file;
  uint32_t current;
  uint32_t copied = 0;
  int rc;

  rc = fat_resolve_path_view(path, &file);
  if (rc != MYV_EOK) {
    return rc;
  }
  if ((file.attr & FAT_ATTR_DIRECTORY) != 0) {
    return MYV_ESTATE;
  }
  if (file.size + 1U > capacity) {
    return MYV_ERANGE;
  }

  current = file.first_cluster;
  while (copied < file.size && current >= 2U && current < FAT_CLUSTER_END) {
    uint32_t remaining = file.size - copied;
    uint32_t chunk = g_fat_info.bytes_per_sector * g_fat_info.sectors_per_cluster;

    if (chunk > remaining) {
      chunk = remaining;
    }
    rc = fat_read_cluster(current, g_fat_cluster);
    if (rc != MYV_EOK) {
      return rc;
    }
    memcpy(buffer + copied, g_fat_cluster, chunk);
    copied += chunk;
    current = fat_next_cluster(current, &rc);
    if (rc != MYV_EOK) {
      return rc;
    }
  }

  buffer[copied] = '\0';
  *out_size = copied;
  return MYV_EOK;
}

static int fat_count_directory_entries(uint32_t dir_cluster, uint32_t *out_count) {
  uint32_t current = dir_cluster;
  uint32_t count = 0;
  int rc = MYV_EOK;

  while (current >= 2U && current < FAT_CLUSTER_END) {
    size_t offset;
    rc = fat_read_cluster(current, g_fat_cluster);
    if (rc != MYV_EOK) {
      return rc;
    }
    for (offset = 0; offset < (size_t)g_fat_info.bytes_per_sector * g_fat_info.sectors_per_cluster; offset += 32U) {
      struct fat_dirent_view view;
      int parsed = fat_parse_dirent(&g_fat_cluster[offset], &view);
      if (parsed == 0) {
        *out_count = count;
        return MYV_EOK;
      }
      if (parsed < 0) {
        continue;
      }
      ++count;
    }
    current = fat_next_cluster(current, &rc);
    if (rc != MYV_EOK) {
      return rc;
    }
  }
  *out_count = count;
  return MYV_EOK;
}

static int fat_check_required_layout(void) {
  static const char *required[] = {"/bin", "/etc", "/tmp"};
  size_t i;

  for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
    struct fat_dirent_view view;
    int rc = fat_resolve_path_view(required[i], &view);
    if (rc != MYV_EOK) {
      return rc;
    }
    if ((view.attr & FAT_ATTR_DIRECTORY) == 0) {
      return MYV_ESTATE;
    }
  }
  return MYV_EOK;
}

void fat_init(void) {
  uint8_t bpb[FAT_SECTOR_SIZE];
  uint32_t total_sectors;
  uint32_t fat_size_sectors;
  uint32_t data_sectors;
  uint32_t cluster_count;
  uint16_t signature;
  uint32_t sample_size = 0;
  int rc;

  memset(&g_fat_info, 0, sizeof(g_fat_info));
  copy_cstr(g_fat_info.sample_path, sizeof(g_fat_info.sample_path), "/etc/motd.txt");

  if (!blk_get_info()->initialized) {
    fat_set_error(MYV_ESTATE);
    return;
  }
  rc = fat_read_lba(0, bpb);
  if (rc != MYV_EOK) {
    fat_set_error(rc);
    return;
  }

  signature = rd16(&bpb[510]);
  if (signature != 0xaa55U) {
    fat_set_error(MYV_ENODEV);
    return;
  }

  g_fat_info.bytes_per_sector = rd16(&bpb[11]);
  g_fat_info.sectors_per_cluster = bpb[13];
  g_fat_info.reserved_sectors = rd16(&bpb[14]);
  g_fat_info.fat_count = bpb[16];
  total_sectors = rd16(&bpb[19]);
  if (total_sectors == 0U) {
    total_sectors = rd32(&bpb[32]);
  }
  fat_size_sectors = rd16(&bpb[22]);
  if (fat_size_sectors == 0U) {
    fat_size_sectors = rd32(&bpb[36]);
  }
  g_fat_info.fat_size_sectors = fat_size_sectors;
  g_fat_info.total_sectors = total_sectors;
  g_fat_info.root_cluster = rd32(&bpb[44]);
  memcpy(g_fat_info.volume_label, &bpb[71], 11);
  g_fat_info.volume_label[11] = '\0';

  if (g_fat_info.bytes_per_sector != FAT_SECTOR_SIZE ||
      g_fat_info.sectors_per_cluster == 0U ||
      g_fat_info.fat_count == 0U ||
      g_fat_info.root_cluster < 2U ||
      g_fat_info.bytes_per_sector * g_fat_info.sectors_per_cluster > sizeof(g_fat_cluster)) {
    fat_set_error(MYV_EINVAL);
    return;
  }

  g_fat_info.fat_begin_lba = g_fat_info.reserved_sectors;
  g_fat_info.data_begin_lba = g_fat_info.reserved_sectors +
                              g_fat_info.fat_count * g_fat_info.fat_size_sectors;
  data_sectors = g_fat_info.total_sectors - g_fat_info.data_begin_lba;
  cluster_count = data_sectors / g_fat_info.sectors_per_cluster;
  g_fat_info.cluster_count = cluster_count;

  if (cluster_count < 65525U) {
    fat_set_error(MYV_EINVAL);
    return;
  }

  rc = fat_count_directory_entries(g_fat_info.root_cluster, &g_fat_info.root_entries);
  if (rc != MYV_EOK) {
    fat_set_error(rc);
    return;
  }

  rc = fat_check_required_layout();
  if (rc != MYV_EOK) {
    fat_set_error(rc);
    return;
  }
  g_fat_info.required_layout_ok = 1;

  rc = fat_read_file_internal("/etc/motd.txt", g_fat_info.sample_preview,
                              (uint32_t)sizeof(g_fat_info.sample_preview), &sample_size);
  if (rc == MYV_EOK) {
    g_fat_info.sample_file_size = sample_size;
    g_fat_info.can_read_files = 1;
  } else {
    g_fat_info.sample_preview[0] = '\0';
    g_fat_info.sample_file_size = 0;
    g_fat_info.can_read_files = 0;
  }

  g_fat_info.mounted = 1;
  g_fat_info.last_error = MYV_EOK;

  log_printf("fat init: mounted=%s label=%s root_cluster=%lu root_entries=%lu layout=%s sample_read=%s\n",
             g_fat_info.mounted ? "yes" : "no",
             g_fat_info.volume_label,
             (uint64_t)g_fat_info.root_cluster,
             (uint64_t)g_fat_info.root_entries,
             g_fat_info.required_layout_ok ? "ok" : "missing",
             g_fat_info.can_read_files ? "yes" : "no");
}

void fat_print_info(void) {
  log_printf("fat32 status:\n");
  log_printf("  mounted=%s last_error=%lu (%s)\n",
             g_fat_info.mounted ? "yes" : "no",
             (uint64_t)g_fat_info.last_error,
             error_string(g_fat_info.last_error));
  log_printf("  volume label=%s bytes_per_sector=%lu sectors_per_cluster=%lu total_sectors=%lu\n",
             g_fat_info.volume_label,
             (uint64_t)g_fat_info.bytes_per_sector,
             (uint64_t)g_fat_info.sectors_per_cluster,
             (uint64_t)g_fat_info.total_sectors);
  log_printf("  reserved=%lu fats=%lu fat_size=%lu root_cluster=%lu data_begin_lba=%lu cluster_count=%lu\n",
             (uint64_t)g_fat_info.reserved_sectors,
             (uint64_t)g_fat_info.fat_count,
             (uint64_t)g_fat_info.fat_size_sectors,
             (uint64_t)g_fat_info.root_cluster,
             (uint64_t)g_fat_info.data_begin_lba,
             (uint64_t)g_fat_info.cluster_count);
  log_printf("  root summary: entries=%lu required_dirs(/bin,/etc,/tmp)=%s ordinary_file_read=%s\n",
             (uint64_t)g_fat_info.root_entries,
             g_fat_info.required_layout_ok ? "ok" : "missing",
             g_fat_info.can_read_files ? "ok" : "not-ready");
  log_printf("  layering: virtio-blk sector I/O -> FAT32 subset -> future VFS -> future user loader/syscalls\n");
  log_printf("  sample file: path=%s size=%lu preview=%s\n",
             g_fat_info.sample_path,
             (uint64_t)g_fat_info.sample_file_size,
             g_fat_info.can_read_files ? g_fat_info.sample_preview : "(unavailable)");
  log_printf("  implemented now: mount, BPB parse, root scan, required dir validation, regular file read (short 8.3 names)\n");
  log_printf("  deferred: write support, LFN, fragmented dirs beyond teaching subset, VFS integration, user-facing open/read API\n");
}

const struct fat_info *fat_get_info(void) {
  return &g_fat_info;
}

int fat_lookup_path(const char *path, struct fat_node_info *out) {
  struct fat_dirent_view view;
  int rc;

  if (out == 0) {
    return MYV_EINVAL;
  }
  rc = fat_resolve_path_view(path, &view);
  if (rc != MYV_EOK) {
    return rc;
  }
  memset(out, 0, sizeof(*out));
  copy_cstr(out->name, sizeof(out->name), view.name);
  copy_cstr(out->path, sizeof(out->path), path);
  out->first_cluster = view.first_cluster;
  out->size = view.size;
  out->is_dir = (view.attr & FAT_ATTR_DIRECTORY) != 0;
  return MYV_EOK;
}

int fat_list_directory(const char *path, struct fat_node_info *entries, size_t cap, size_t *out_count) {
  struct fat_dirent_view dir;
  uint32_t dir_cluster;
  uint32_t current;
  size_t count = 0;
  int rc;

  if (entries == 0 || out_count == 0 || cap == 0) {
    return MYV_EINVAL;
  }
  rc = fat_resolve_path_view(path, &dir);
  if (rc != MYV_EOK) {
    return rc;
  }
  if ((dir.attr & FAT_ATTR_DIRECTORY) == 0) {
    return MYV_ESTATE;
  }
  dir_cluster = strcmp(path, "/") == 0 ? g_fat_info.root_cluster : dir.first_cluster;
  current = dir_cluster;

  while (current >= 2U && current < FAT_CLUSTER_END) {
    size_t offset;
    rc = fat_read_cluster(current, g_fat_cluster);
    if (rc != MYV_EOK) {
      return rc;
    }
    for (offset = 0; offset < (size_t)g_fat_info.bytes_per_sector * g_fat_info.sectors_per_cluster; offset += 32U) {
      struct fat_dirent_view view;
      int parsed = fat_parse_dirent(&g_fat_cluster[offset], &view);
      if (parsed == 0) {
        *out_count = count;
        return MYV_EOK;
      }
      if (parsed < 0 || strcmp(view.name, ".") == 0 || strcmp(view.name, "..") == 0) {
        continue;
      }
      if (count >= cap) {
        *out_count = count;
        return MYV_ERANGE;
      }
      memset(&entries[count], 0, sizeof(entries[count]));
      copy_cstr(entries[count].name, sizeof(entries[count].name), view.name);
      fat_build_child_path(path, view.name, entries[count].path, sizeof(entries[count].path));
      entries[count].first_cluster = view.first_cluster;
      entries[count].size = view.size;
      entries[count].is_dir = (view.attr & FAT_ATTR_DIRECTORY) != 0;
      ++count;
    }
    current = fat_next_cluster(current, &rc);
    if (rc != MYV_EOK) {
      return rc;
    }
  }

  *out_count = count;
  return MYV_EOK;
}

int fat_read_file_path(const char *path, char *buffer, uint32_t capacity, uint32_t *out_size) {
  if (buffer == 0 || out_size == 0) {
    return MYV_EINVAL;
  }
  return fat_read_file_internal(path, buffer, capacity, out_size);
}


struct fat_fsck_report {
  uint32_t free_clusters;
  uint32_t used_clusters;
  uint32_t bad_clusters;
  uint32_t reserved_clusters;
  uint32_t end_markers;
  uint32_t reachable_clusters;
  uint32_t dir_count;
  uint32_t file_count;
  uint32_t warnings;
  uint32_t errors;
};

static uint32_t fat_cluster_chain_length(uint32_t start_cluster, struct fat_fsck_report *report) {
  uint32_t current = start_cluster;
  uint32_t steps = 0;
  int rc = MYV_EOK;

  if (start_cluster < 2U) {
    return 0;
  }
  while (current >= 2U && current < FAT_CLUSTER_END) {
    ++steps;
    if (steps > g_fat_info.cluster_count) {
      ++report->errors;
      return steps;
    }
    current = fat_next_cluster(current, &rc);
    if (rc != MYV_EOK) {
      ++report->errors;
      return steps;
    }
  }
  return steps;
}

static void fat_fsck_scan_dir(const char *path, unsigned depth, struct fat_fsck_report *report) {
  struct fat_node_info entries[16];
  size_t count = 0;
  size_t i;
  int rc;

  if (depth > 3U) {
    ++report->warnings;
    return;
  }
  rc = fat_list_directory(path, entries, sizeof(entries) / sizeof(entries[0]), &count);
  if (rc != MYV_EOK) {
    ++report->errors;
    return;
  }

  for (i = 0; i < count; ++i) {
    if (entries[i].name[0] == '\0') {
      ++report->errors;
      continue;
    }
    if (entries[i].is_dir) {
      ++report->dir_count;
      report->reachable_clusters += fat_cluster_chain_length(entries[i].first_cluster, report);
      fat_fsck_scan_dir(entries[i].path, depth + 1U, report);
    } else {
      ++report->file_count;
      report->reachable_clusters += fat_cluster_chain_length(entries[i].first_cluster, report);
    }
  }
}

void fat_print_fsck(void) {
  struct fat_fsck_report report;
  uint32_t cluster;

  memset(&report, 0, sizeof(report));

  log_printf("fsck report (detect-only):\n");
  if (!g_fat_info.mounted) {
    log_printf("  status=not-mounted last_error=%lu (%s)\n",
               (uint64_t)g_fat_info.last_error,
               error_string(g_fat_info.last_error));
    log_printf("  note: no auto-repair is provided in this stage\n");
    return;
  }

  log_printf("  bpb: bytes_per_sector=%lu sectors_per_cluster=%lu reserved=%lu fats=%lu fat_size=%lu root_cluster=%lu total_sectors=%lu\n",
             (uint64_t)g_fat_info.bytes_per_sector,
             (uint64_t)g_fat_info.sectors_per_cluster,
             (uint64_t)g_fat_info.reserved_sectors,
             (uint64_t)g_fat_info.fat_count,
             (uint64_t)g_fat_info.fat_size_sectors,
             (uint64_t)g_fat_info.root_cluster,
             (uint64_t)g_fat_info.total_sectors);
  if (g_fat_info.bytes_per_sector != FAT_SECTOR_SIZE ||
      g_fat_info.sectors_per_cluster == 0U ||
      g_fat_info.root_cluster < 2U) {
    ++report.errors;
  }

  for (cluster = 2U; cluster < g_fat_info.cluster_count + 2U; ++cluster) {
    int fat_rc = MYV_EOK;
    uint32_t next = fat_next_cluster(cluster, &fat_rc);
    if (fat_rc != MYV_EOK) {
      ++report.errors;
      continue;
    }
    if (next == FAT_INVALID_CLUSTER) {
      continue;
    }
    if (next == 0U) {
      ++report.free_clusters;
    } else if (next == 0x0ffffff7UL) {
      ++report.bad_clusters;
      ++report.warnings;
    } else if (next >= FAT_CLUSTER_END) {
      ++report.end_markers;
      ++report.used_clusters;
    } else if (next < 2U || next >= g_fat_info.cluster_count + 2U) {
      ++report.errors;
    } else {
      ++report.used_clusters;
    }
  }

  log_printf("  fat: readable=yes used=%lu free=%lu bad=%lu reserved=%lu end_markers=%lu\n",
             (uint64_t)report.used_clusters,
             (uint64_t)report.free_clusters,
             (uint64_t)report.bad_clusters,
             (uint64_t)report.reserved_clusters,
             (uint64_t)report.end_markers);

  if (fat_check_required_layout() != MYV_EOK) {
    ++report.errors;
  }
  report.dir_count = 1;
  report.reachable_clusters += fat_cluster_chain_length(g_fat_info.root_cluster, &report);
  fat_fsck_scan_dir("/", 0U, &report);

  log_printf("  directories: root_entries=%lu required_dirs(/bin,/etc,/tmp)=%s scanned_dirs=%lu scanned_files=%lu\n",
             (uint64_t)g_fat_info.root_entries,
             g_fat_info.required_layout_ok ? "ok" : "missing",
             (uint64_t)report.dir_count,
             (uint64_t)report.file_count);
  log_printf("  cluster usage: reachable=%lu total_data_clusters=%lu\n",
             (uint64_t)report.reachable_clusters,
             (uint64_t)g_fat_info.cluster_count);
  log_printf("  result: warnings=%lu errors=%lu\n",
             (uint64_t)report.warnings,
             (uint64_t)report.errors);
  log_printf("  note: fsck is detect-only in stage 6.4; no automatic repair or write-back is performed\n");
}


