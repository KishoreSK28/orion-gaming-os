/* ORION Virtual Filesystem (VFS) + In-Memory RAMFS */

#ifndef ORION_FS_VFS_H
#define ORION_FS_VFS_H

#include "orion/types.h"

#define VFS_PATH_MAX        128
#define VFS_MAX_NODES       64
#define VFS_MAX_FDS         16
#define VFS_MAX_FILE_SIZE   (64ULL * 1024ULL)

#define VFS_TYPE_FILE       1U
#define VFS_TYPE_DIR        2U

#define VFS_O_RDONLY        (1U << 0)
#define VFS_O_WRONLY        (1U << 1)
#define VFS_O_RDWR          (VFS_O_RDONLY | VFS_O_WRONLY)
#define VFS_O_CREAT         (1U << 2)
#define VFS_O_TRUNC         (1U << 3)

#define VFS_OK               0
#define VFS_ERR_INVALID     -1
#define VFS_ERR_NOENT       -2
#define VFS_ERR_EXIST       -3
#define VFS_ERR_NOSPC       -4
#define VFS_ERR_BADFD       -5
#define VFS_ERR_ISDIR       -6
#define VFS_ERR_TRAVERSAL   -7

struct vfs_stat {
    uint32_t type;
    uint32_t inode;
    uint64_t size;
};

/* Mount root RAMFS and populate /etc/orion-release and /tmp. */
int vfs_init(void);

int vfs_mkdir(const char *path);
int vfs_open(const char *path, uint32_t flags);
int64_t vfs_read(int fd, void *buf, size_t count);
int64_t vfs_write(int fd, const void *buf, size_t count);
int vfs_close(int fd);
int vfs_stat(const char *path, struct vfs_stat *out);
int vfs_unlink(const char *path);

#endif /* ORION_FS_VFS_H */
