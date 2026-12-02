/* ORION Ring 3 Adversarial Fault Test — Dereferences Kernel Memory
 *
 * Must trigger a Ring 3 #PF (error_code bit 2 set), terminate ONLY this
 * user task, and leave the Ring 0 kernel running cleanly.
 */

#include <stdint.h>

#define SYS_EXIT   3ULL
#define SYS_WRITE  4ULL

static inline int64_t u_syscall3(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a1), "S"(a2), "d"(a3)
        : "memory", "rcx", "r11"
    );
    return ret;
}

__attribute__((section(".text.start")))
void _start(void) {
    const char *msg = "RING3_FAULT: dereferencing kernel address 0xFFFFFFFF80200000\n";
    uint64_t len = 0;
    while (msg[len] != '\0') len++;
    u_syscall3(SYS_WRITE, 1, (uint64_t)msg, len);

    /* Deliberate privilege violation: Ring 3 read of Ring 0 kernel memory */
    volatile uint64_t *kernel_ptr = (volatile uint64_t *)0xFFFFFFFF80200000ULL;
    volatile uint64_t stolen = *kernel_ptr;
    (void)stolen;

    /* Should NEVER reach here */
    const char *fail = "RING3_FAULT: FAIL (survived kernel dereference!)\n";
    len = 0;
    while (fail[len] != '\0') len++;
    u_syscall3(SYS_WRITE, 1, (uint64_t)fail, len);
    u_syscall3(SYS_EXIT, 1, 0, 0);
    for (;;) {}
}
