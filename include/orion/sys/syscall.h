/* ORION Syscall Interface (int 0x80 Software Trap Gate)
 *
 * Calling convention:
 *   rax = syscall number
 *   rdi = arg1, rsi = arg2, rdx = arg3, r10 = arg4
 *   Return value in rax (negative errno on error)
 */

#ifndef ORION_SYS_SYSCALL_H
#define ORION_SYS_SYSCALL_H

#include "orion/types.h"

#define SYS_GETPID     1ULL
#define SYS_YIELD      2ULL
#define SYS_EXIT       3ULL
#define SYS_WRITE      4ULL
#define SYS_UPTIME_MS  5ULL
#define SYS_FS_STAT    6ULL
#define SYS_READ       7ULL

#define SYSCALL_ERR_NOENT  (-2LL)
#define SYSCALL_ERR_FAULT  (-14LL)   /* -EFAULT */
#define SYSCALL_ERR_INVAL  (-22LL)   /* -EINVAL */
#define SYSCALL_ERR_NOSYS  (-38LL)   /* -ENOSYS */

#define USER_ADDR_LIMIT    0x0000800000000000ULL

/* Register the syscall dispatcher on IDT vector 0x80. */
void syscall_init(void);

/* Safe user-memory copy helpers (canonical bounds + PTE_USER verification). */
int copy_from_user(void *dst, const void *user_src, size_t len);
int copy_to_user(void *user_dst, const void *src, size_t len);

/* Invoke a syscall via the real x86_64 int 0x80 trap gate. */
static inline int64_t orion_syscall3(uint64_t num, uint64_t a1,
                                     uint64_t a2, uint64_t a3) {
    int64_t ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a1), "S"(a2), "d"(a3)
        : "memory", "rcx", "r11"
    );
    return ret;
}

#endif /* ORION_SYS_SYSCALL_H */
