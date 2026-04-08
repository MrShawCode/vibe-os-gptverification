#ifndef MYVIBEOS_VFS_H
#define MYVIBEOS_VFS_H

#include "types.h"

#define VFS_NODE_DIR 1U
#define VFS_NODE_FILE 2U

struct vnode {
  char path[32];
  char name[16];
  const char *fs_type;
  uint32_t backend_id;
  uint32_t size;
  uint32_t type;
};

struct file {
  struct vnode vnode;
  uint32_t offset;
};

struct vfs_ops {
  int (*lookup)(const char *path, struct vnode *out);
  int (*list)(const char *path, struct vnode *entries, size_t cap, size_t *out_count);
  int (*read)(const char *path, char *buffer, uint32_t capacity, uint32_t *out_size);
};

struct mount {
  const char *mount_point;
  const char *fs_type;
  const char *device;
  const struct vfs_ops *ops;
  struct vnode root;
  int mounted;
};

void vfs_init(void);
void vfs_print_mounts(void);
void vfs_print_tree(void);
const struct mount *vfs_root_mount(void);

#endif
