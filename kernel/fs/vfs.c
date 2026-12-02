/* ORION Virtual Filesystem (VFS) + In-Memory RAMFS implementation */

#include "orion/fs/vfs.h"
#include "orion/mm/heap.h"

struct vfs_node {
    bool     used;
    uint32_t inode;
    uint32_t type;
    char     path[VFS_PATH_MAX];
    uint8_t *data;
    size_t   size;
    size_t   capacity;
};

struct vfs_fd {
    bool     used;
    int      node_idx;
    uint32_t flags;
    size_t   offset;
};

static struct vfs_node nodes[VFS_MAX_NODES];
static struct vfs_fd   fds[VFS_MAX_FDS];
static uint32_t next_inode = 1;
static bool vfs_ready = false;

static size_t kstrlen(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') n++;
    return n;
}

static bool kstreq(const char *a, const char *b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return false;
        i++;
    }
    return a[i] == b[i];
}

static void kstrcpy_safe(char *dst, const char *src, size_t max_len) {
    size_t i = 0;
    while (i + 1 < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* Reject null, relative paths, oversized paths, and ".." traversal */
static int validate_path(const char *path) {
    if (!path || path[0] != '/') {
        return VFS_ERR_INVALID;
    }
    size_t len = 0;
    while (path[len] != '\0') {
        if (len >= VFS_PATH_MAX - 1) {
            return VFS_ERR_INVALID;
        }
        if (path[len] == '.' && path[len + 1] == '.') {
            bool left_ok  = (len == 0 || path[len - 1] == '/');
            bool right_ok = (path[len + 2] == '\0' || path[len + 2] == '/');
            if (left_ok && right_ok) {
                return VFS_ERR_TRAVERSAL;
            }
        }
        len++;
    }
    return VFS_OK;
}

static int find_node(const char *path) {
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (nodes[i].used && kstreq(nodes[i].path, path)) {
            return i;
        }
    }
    return -1;
}

static int alloc_node(const char *path, uint32_t type) {
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!nodes[i].used) {
            nodes[i].used = true;
            nodes[i].inode = next_inode++;
            nodes[i].type = type;
            kstrcpy_safe(nodes[i].path, path, VFS_PATH_MAX);
            nodes[i].data = NULL;
            nodes[i].size = 0;
            nodes[i].capacity = 0;
            return i;
        }
    }
    return -1;
}

int vfs_init(void) {
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        nodes[i].used = false;
        nodes[i].data = NULL;
        nodes[i].size = 0;
        nodes[i].capacity = 0;
    }
    for (int i = 0; i < VFS_MAX_FDS; i++) {
        fds[i].used = false;
    }
    next_inode = 1;
    vfs_ready = true;

    /* Mount root directory and standard system files */
    if (alloc_node("/", VFS_TYPE_DIR) < 0) return VFS_ERR_NOSPC;
    if (vfs_mkdir("/etc") != VFS_OK) return VFS_ERR_NOSPC;
    if (vfs_mkdir("/tmp") != VFS_OK) return VFS_ERR_NOSPC;

    int fd = vfs_open("/etc/orion-release", VFS_O_RDWR | VFS_O_CREAT | VFS_O_TRUNC);
    if (fd < 0) {
        return fd;
    }
    const char *rel = "ORION OS x86_64 Kernel v0.3\n";
    vfs_write(fd, rel, kstrlen(rel));
    vfs_close(fd);

    return VFS_OK;
}

int vfs_mkdir(const char *path) {
    if (!vfs_ready) return VFS_ERR_INVALID;
    int rc = validate_path(path);
    if (rc != VFS_OK) return rc;
    if (find_node(path) >= 0) return VFS_ERR_EXIST;
    if (alloc_node(path, VFS_TYPE_DIR) < 0) return VFS_ERR_NOSPC;
    return VFS_OK;
}

int vfs_open(const char *path, uint32_t flags) {
    if (!vfs_ready) return VFS_ERR_INVALID;
    int rc = validate_path(path);
    if (rc != VFS_OK) return rc;

    int idx = find_node(path);
    if (idx < 0) {
        if (!(flags & VFS_O_CREAT)) {
            return VFS_ERR_NOENT;
        }
        idx = alloc_node(path, VFS_TYPE_FILE);
        if (idx < 0) {
            return VFS_ERR_NOSPC;
        }
    } else if (nodes[idx].type == VFS_TYPE_DIR) {
        return VFS_ERR_ISDIR;
    }

    if ((flags & VFS_O_TRUNC) && (flags & VFS_O_WRONLY)) {
        nodes[idx].size = 0;
    }

    for (int fd = 0; fd < VFS_MAX_FDS; fd++) {
        if (!fds[fd].used) {
            fds[fd].used = true;
            fds[fd].node_idx = idx;
            fds[fd].flags = flags;
            fds[fd].offset = 0;
            return fd;
        }
    }
    return VFS_ERR_NOSPC;
}

int64_t vfs_read(int fd, void *buf, size_t count) {
    if (!vfs_ready || !buf || fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) {
        return VFS_ERR_BADFD;
    }
    if (!(fds[fd].flags & VFS_O_RDONLY)) {
        return VFS_ERR_INVALID;
    }
    struct vfs_node *n = &nodes[fds[fd].node_idx];
    if (fds[fd].offset >= n->size) {
        return 0;
    }
    size_t avail = n->size - fds[fd].offset;
    size_t to_read = (count < avail) ? count : avail;

    uint8_t *dst = (uint8_t *)buf;
    for (size_t i = 0; i < to_read; i++) {
        dst[i] = n->data[fds[fd].offset + i];
    }
    fds[fd].offset += to_read;
    return (int64_t)to_read;
}

int64_t vfs_write(int fd, const void *buf, size_t count) {
    if (!vfs_ready || !buf || fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) {
        return VFS_ERR_BADFD;
    }
    if (!(fds[fd].flags & VFS_O_WRONLY)) {
        return VFS_ERR_INVALID;
    }
    if (count == 0) {
        return 0;
    }
    if (count > VFS_MAX_FILE_SIZE || fds[fd].offset > VFS_MAX_FILE_SIZE - count) {
        return VFS_ERR_NOSPC;
    }

    struct vfs_node *n = &nodes[fds[fd].node_idx];
    size_t needed = fds[fd].offset + count;
    if (needed > n->capacity) {
        size_t new_cap = (needed + 255ULL) & ~255ULL;
        if (new_cap > VFS_MAX_FILE_SIZE) new_cap = VFS_MAX_FILE_SIZE;
        uint8_t *new_buf = (uint8_t *)kzalloc(new_cap);
        if (!new_buf) {
            return VFS_ERR_NOSPC;
        }
        if (n->data) {
            for (size_t i = 0; i < n->size; i++) {
                new_buf[i] = n->data[i];
            }
            kfree(n->data);
        }
        n->data = new_buf;
        n->capacity = new_cap;
    }

    const uint8_t *src = (const uint8_t *)buf;
    for (size_t i = 0; i < count; i++) {
        n->data[fds[fd].offset + i] = src[i];
    }
    fds[fd].offset += count;
    if (fds[fd].offset > n->size) {
        n->size = fds[fd].offset;
    }
    return (int64_t)count;
}

int vfs_close(int fd) {
    if (!vfs_ready || fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) {
        return VFS_ERR_BADFD;
    }
    fds[fd].used = false;
    return VFS_OK;
}

int vfs_stat(const char *path, struct vfs_stat *out) {
    if (!vfs_ready || !out) return VFS_ERR_INVALID;
    int rc = validate_path(path);
    if (rc != VFS_OK) return rc;
    int idx = find_node(path);
    if (idx < 0) return VFS_ERR_NOENT;

    out->type  = nodes[idx].type;
    out->inode = nodes[idx].inode;
    out->size  = (uint64_t)nodes[idx].size;
    return VFS_OK;
}

int vfs_unlink(const char *path) {
    if (!vfs_ready) return VFS_ERR_INVALID;
    int rc = validate_path(path);
    if (rc != VFS_OK) return rc;
    int idx = find_node(path);
    if (idx < 0) return VFS_ERR_NOENT;
    if (nodes[idx].type == VFS_TYPE_DIR) return VFS_ERR_ISDIR;

    if (nodes[idx].data) {
        kfree(nodes[idx].data);
        nodes[idx].data = NULL;
    }
    nodes[idx].size = 0;
    nodes[idx].capacity = 0;
    nodes[idx].used = false;
    return VFS_OK;
}
