#include "vfs.h"

#include "debug.h"
#include "error.h"
#include "fat32.h"
#include "log.h"
#include "string.h"

#define VFS_TREE_CAP 8
#define VFS_READ_PREVIEW_CAP 64

static struct mount g_root_mount;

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

static const char *basename_from_path(const char *path) {
  const char *name = path;

  while (*path != '\0') {
    if (*path == '/') {
      name = path + 1;
    }
    ++path;
  }
  if (*name == '\0') {
    return "/";
  }
  return name;
}

static void fat_node_to_vnode(const struct fat_node_info *node, struct vnode *out) {
  memset(out, 0, sizeof(*out));
  copy_cstr(out->path, sizeof(out->path), node->path);
  copy_cstr(out->name, sizeof(out->name), basename_from_path(node->path));
  out->fs_type = "fat32";
  out->backend_id = node->first_cluster;
  out->size = node->size;
  out->type = node->is_dir ? VFS_NODE_DIR : VFS_NODE_FILE;
}

static int vfs_fat_lookup(const char *path, struct vnode *out) {
  struct fat_node_info node;
  int rc = fat_lookup_path(path, &node);

  if (rc != MYV_EOK) {
    return rc;
  }
  fat_node_to_vnode(&node, out);
  return MYV_EOK;
}

static int vfs_fat_list(const char *path, struct vnode *entries, size_t cap, size_t *out_count) {
  struct fat_node_info fat_entries[VFS_TREE_CAP];
  size_t list_cap = cap > VFS_TREE_CAP ? VFS_TREE_CAP : cap;
  size_t i;
  int rc = fat_list_directory(path, fat_entries, list_cap, out_count);

  if (rc != MYV_EOK) {
    return rc;
  }
  for (i = 0; i < *out_count; ++i) {
    fat_node_to_vnode(&fat_entries[i], &entries[i]);
  }
  return MYV_EOK;
}

static int vfs_fat_read(const char *path, char *buffer, uint32_t capacity, uint32_t *out_size) {
  return fat_read_file_path(path, buffer, capacity, out_size);
}

static const struct vfs_ops g_fat_vfs_ops = {
    vfs_fat_lookup,
    vfs_fat_list,
    vfs_fat_read,
};

void vfs_init(void) {
  memset(&g_root_mount, 0, sizeof(g_root_mount));
  g_root_mount.mount_point = "/";
  g_root_mount.fs_type = "fat32";
  g_root_mount.device = "virtio-blk0";
  g_root_mount.ops = &g_fat_vfs_ops;
  g_root_mount.mounted = fat_get_info()->mounted;

  if (g_root_mount.mounted) {
    MYV_ASSERT(g_root_mount.ops->lookup("/", &g_root_mount.root) == MYV_EOK);
  }

  log_printf("vfs init: root mounted=%s mount_point=%s fs=%s device=%s\n",
             g_root_mount.mounted ? "yes" : "no",
             g_root_mount.mount_point,
             g_root_mount.fs_type,
             g_root_mount.device);
}

void vfs_print_mounts(void) {
  log_printf("mount table:\n");
  log_printf("  mount_point=%s fs=%s device=%s mounted=%s\n",
             g_root_mount.mount_point,
             g_root_mount.fs_type,
             g_root_mount.device,
             g_root_mount.mounted ? "yes" : "no");
  log_printf("  root vnode: type=%s backend_cluster=%lu path=%s size=%lu\n",
             g_root_mount.root.type == VFS_NODE_DIR ? "dir" : "file",
             (uint64_t)g_root_mount.root.backend_id,
             g_root_mount.root.path,
             (uint64_t)g_root_mount.root.size);
  log_printf("  vfs model: single mount tree for now, FAT32 is mounted at / and backs the real on-image layout directly\n");
}

void vfs_print_tree(void) {
  struct vnode root_entries[VFS_TREE_CAP];
  size_t root_count = 0;
  size_t i;

  log_printf("vfs tree:\n");
  log_printf("/  [fs=%s mount=%s]\n", g_root_mount.fs_type, g_root_mount.mount_point);
  if (!g_root_mount.mounted) {
    log_printf("  (root filesystem is not mounted)\n");
    return;
  }
  if (g_root_mount.ops->list("/", root_entries, VFS_TREE_CAP, &root_count) != MYV_EOK) {
    log_printf("  (failed to enumerate root directory)\n");
    return;
  }

  for (i = 0; i < root_count; ++i) {
    struct vnode *node = &root_entries[i];
    log_printf("  %s%s\n", node->path, node->type == VFS_NODE_DIR ? "/" : "");
    if (node->type == VFS_NODE_DIR) {
      struct vnode children[VFS_TREE_CAP];
      size_t child_count = 0;
      size_t j;

      if (g_root_mount.ops->list(node->path, children, VFS_TREE_CAP, &child_count) != MYV_EOK) {
        continue;
      }
      for (j = 0; j < child_count; ++j) {
        log_printf("    %s%s", children[j].path, children[j].type == VFS_NODE_DIR ? "/" : "");
        if (children[j].type == VFS_NODE_FILE) {
          char preview[VFS_READ_PREVIEW_CAP];
          uint32_t size = 0;
          if (g_root_mount.ops->read(children[j].path, preview, sizeof(preview), &size) == MYV_EOK) {
            log_printf(" size=%lu preview=%s", (uint64_t)size, preview);
          } else {
            log_printf(" size=%lu", (uint64_t)children[j].size);
          }
        }
        log_printf("\n");
      }
    }
  }
  log_printf("  note: VFS root mirrors the real FAT32 image layout directly; no synthetic directories are inserted here\n");
}

const struct mount *vfs_root_mount(void) {
  return &g_root_mount;
}
