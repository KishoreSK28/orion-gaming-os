/* ORION Syscall Dispatcher with safe copy_from_user / copy_to_user validation */

#include "orion/sys/syscall.h"
#include "orion/arch/x86_64/idt.h"
#include "orion/arch/x86_64/paging.h"
#include "orion/mm/pmm.h"
#include "orion/drivers/serial.h"
#include "orion/drivers/pit.h"
#include "orion/drivers/keyboard.h"
#include "orion/proc/proc.h"
#include "orion/fs/vfs.h"

#define SYSCALL_MAX_IO_LEN 4096ULL

static int validate_user_range(uint64_t uaddr, size_t len, bool require_write) {
    if (len == 0) {
        return 0;
    }
    if (uaddr == 0 || uaddr >= USER_ADDR_LIMIT) {
        return (int)SYSCALL_ERR_FAULT;
    }
    /* Overflow-safe upper bound check */
    if (len > (size_t)(USER_ADDR_LIMIT - uaddr)) {
        return (int)SYSCALL_ERR_FAULT;
    }

    struct orion_task *cur = proc_current();
    uint64_t pml4 = (cur && cur->pml4_phys != 0) ? cur->pml4_phys : vmm_kernel_pml4();

    uint64_t start_page = uaddr & ~(PAGE_SIZE - 1ULL);
    uint64_t end_addr   = uaddr + (uint64_t)len - 1ULL;
    uint64_t end_page   = end_addr & ~(PAGE_SIZE - 1ULL);

    for (uint64_t page = start_page; ; page += PAGE_SIZE) {
        uint64_t pte = 0;
        if (vmm_get_pte(pml4, page, &pte) != VMM_OK) {
            return (int)SYSCALL_ERR_FAULT;
        }
        if (!(pte & PTE_PRESENT) || !(pte & PTE_USER)) {
            return (int)SYSCALL_ERR_FAULT;
        }
        if (require_write && !(pte & PTE_WRITABLE)) {
            return (int)SYSCALL_ERR_FAULT;
        }
        if (page == end_page) {
            break;
        }
    }

    return 0;
}

int copy_from_user(void *dst, const void *user_src, size_t len) {
    if (!dst) {
        return (int)SYSCALL_ERR_INVAL;
    }
    int rc = validate_user_range((uint64_t)user_src, len, false);
    if (rc != 0) {
        return rc;
    }
    const uint8_t *s = (const uint8_t *)user_src;
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < len; i++) {
        d[i] = s[i];
    }
    return 0;
}

int copy_to_user(void *user_dst, const void *src, size_t len) {
    if (!src) {
        return (int)SYSCALL_ERR_INVAL;
    }
    int rc = validate_user_range((uint64_t)user_dst, len, true);
    if (rc != 0) {
        return rc;
    }
    const uint8_t *s = (const uint8_t *)src;
    uint8_t *d = (uint8_t *)user_dst;
    for (size_t i = 0; i < len; i++) {
        d[i] = s[i];
    }
    return 0;
}

static int64_t sys_write(bool from_user, uint64_t fd, uint64_t buf_addr, uint64_t len) {
    if (fd != 1ULL && fd != 2ULL) {
        return SYSCALL_ERR_INVAL;
    }
    if (len == 0 || len > SYSCALL_MAX_IO_LEN) {
        return SYSCALL_ERR_INVAL;
    }
    if (buf_addr == 0) {
        return SYSCALL_ERR_FAULT;
    }

    if (from_user) {
        char kbuf[256];
        uint64_t remaining = len;
        uint64_t off = 0;
        while (remaining > 0) {
            size_t chunk = (remaining > sizeof(kbuf)) ? sizeof(kbuf) : (size_t)remaining;
            int rc = copy_from_user(kbuf, (const void *)(buf_addr + off), chunk);
            if (rc != 0) {
                return (int64_t)rc;
            }
            for (size_t i = 0; i < chunk; i++) {
                serial_putc(kbuf[i]);
            }
            off += chunk;
            remaining -= chunk;
        }
        return (int64_t)len;
    }

    const char *buf = (const char *)buf_addr;
    for (uint64_t i = 0; i < len; i++) {
        serial_putc(buf[i]);
    }
    return (int64_t)len;
}

static int64_t sys_read(bool from_user, uint64_t fd, uint64_t buf_addr, uint64_t len) {
    if (fd != 0ULL) {
        return SYSCALL_ERR_INVAL;
    }
    if (len == 0 || len > SYSCALL_MAX_IO_LEN) {
        return SYSCALL_ERR_INVAL;
    }
    if (buf_addr == 0) {
        return SYSCALL_ERR_FAULT;
    }

    char kbuf[128];
    size_t max_read = (len > sizeof(kbuf)) ? sizeof(kbuf) : (size_t)len;
    size_t n = 0;
    while (n < max_read) {
        char c = 0;
        if (!kbd_getchar_nonblock(&c)) {
            break;
        }
        kbuf[n++] = c;
    }

    if (n == 0) {
        return 0;
    }

    if (from_user) {
        int rc = copy_to_user((void *)buf_addr, kbuf, n);
        if (rc != 0) {
            return (int64_t)rc;
        }
    } else {
        char *dst = (char *)buf_addr;
        for (size_t i = 0; i < n; i++) {
            dst[i] = kbuf[i];
        }
    }
    return (int64_t)n;
}

static int64_t sys_fs_stat(bool from_user, uint64_t path_addr, uint64_t stat_addr) {
    if (path_addr == 0 || stat_addr == 0) {
        return SYSCALL_ERR_FAULT;
    }

    char kpath[VFS_PATH_MAX];
    struct vfs_stat kst;

    if (from_user) {
        /* Copy path byte-by-byte with per-byte user-range verification */
        size_t i = 0;
        for (; i < VFS_PATH_MAX - 1; i++) {
            char ch = 0;
            int rc = copy_from_user(&ch, (const void *)(path_addr + i), 1);
            if (rc != 0) {
                return (int64_t)rc;
            }
            kpath[i] = ch;
            if (ch == '\0') {
                break;
            }
        }
        kpath[VFS_PATH_MAX - 1] = '\0';
        int rc = vfs_stat(kpath, &kst);
        if (rc != VFS_OK) {
            return SYSCALL_ERR_NOENT;
        }
        int crc = copy_to_user((void *)stat_addr, &kst, sizeof(kst));
        return (crc == 0) ? 0 : (int64_t)crc;
    }

    int rc = vfs_stat((const char *)path_addr, (struct vfs_stat *)stat_addr);
    return (rc == VFS_OK) ? 0 : SYSCALL_ERR_NOENT;
}

static void syscall_dispatch(struct interrupt_frame *frame) {
    bool from_user = ((frame->cs & 3ULL) == 3ULL);
    uint64_t num = frame->rax;
    uint64_t a1  = frame->rdi;
    uint64_t a2  = frame->rsi;
    uint64_t a3  = frame->rdx;

    int64_t ret = SYSCALL_ERR_NOSYS;

    switch (num) {
        case SYS_GETPID: {
            struct orion_task *cur = proc_current();
            ret = cur ? (int64_t)cur->pid : 0;
            break;
        }
        case SYS_YIELD:
            proc_yield();
            ret = 0;
            break;
        case SYS_EXIT:
            proc_exit();
            ret = 0;
            break;
        case SYS_WRITE:
            ret = sys_write(from_user, a1, a2, a3);
            break;
        case SYS_UPTIME_MS:
            ret = (int64_t)pit_uptime_ms();
            break;
        case SYS_FS_STAT:
            ret = sys_fs_stat(from_user, a1, a2);
            break;
        case SYS_READ:
            ret = sys_read(from_user, a1, a2, a3);
            break;
        default:
            ret = SYSCALL_ERR_NOSYS;
            break;
    }

    frame->rax = (uint64_t)ret;
}

void syscall_init(void) {
    idt_register_syscall(syscall_dispatch);
}
