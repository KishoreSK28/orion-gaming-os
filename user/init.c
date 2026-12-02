/* ORION Ring 3 /bin/init (PID 1) — Freestanding Static ELF64 User Program */

#include <stdint.h>

#define SYS_GETPID  1ULL
#define SYS_YIELD   2ULL
#define SYS_EXIT    3ULL
#define SYS_WRITE   4ULL
#define SYS_READ    7ULL
#define EFAULT_ERR  (-14LL)

/* BSS variable to verify ELF64 loader zeros [p_filesz, p_memsz) */
static volatile uint64_t bss_canary[4];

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

static void u_puts(const char *s) {
    uint64_t len = 0;
    while (s[len] != '\0') len++;
    u_syscall3(SYS_WRITE, 1, (uint64_t)s, len);
}

static int u_streq(const char *a, const char *b) {
    uint64_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

/* Interactive Ring 3 micro-shell reading lines via SYS_READ(0, ...) */
static void run_ring3_shell(void) {
    char line[64];
    for (int cmds = 0; cmds < 8; cmds++) {
        uint64_t pos = 0;
        while (pos < sizeof(line) - 1) {
            char c = 0;
            int64_t n = u_syscall3(SYS_READ, 0, (uint64_t)&c, 1);
            if (n <= 0) {
                return;
            }
            if (c == '\n' || c == '\r') {
                break;
            }
            line[pos++] = c;
        }
        line[pos] = '\0';
        if (pos == 0) continue;

        if (u_streq(line, "uname")) {
            u_puts("sh> ORION OS x86_64 (Ring 3 Shell)\n");
        } else if (u_streq(line, "help")) {
            u_puts("sh> commands: uname, help, exit\n");
        } else if (u_streq(line, "exit")) {
            u_puts("RING3_SHELL: PASS\n");
            return;
        }
    }
}

__attribute__((section(".text.start")))
void _start(void) {
    int64_t pid = u_syscall3(SYS_GETPID, 0, 0, 0);
    if (pid == 1) {
        u_puts("RING3: /bin/init running as PID 1\n");
    } else {
        u_puts("RING3: FAIL (unexpected PID)\n");
        u_syscall3(SYS_EXIT, 1, 0, 0);
    }

    /* Verify BSS was zero-initialized by elf64_load_user() */
    if (bss_canary[0] != 0 || bss_canary[3] != 0) {
        u_puts("RING3: FAIL (BSS not zeroed)\n");
        u_syscall3(SYS_EXIT, 2, 0, 0);
    }
    bss_canary[0] = 0x12345678ULL;

    /* Adversarial test: passing kernel pointer to SYS_WRITE must return -EFAULT */
    int64_t kptr_rc = u_syscall3(SYS_WRITE, 1, 0xFFFFFFFF80200000ULL, 16);
    if (kptr_rc == EFAULT_ERR) {
        u_puts("RING3_EFAULT: PASS\n");
    } else {
        u_puts("RING3_EFAULT: FAIL\n");
        u_syscall3(SYS_EXIT, 3, 0, 0);
    }

    /* Interactive I/O test: SYS_READ from keyboard ring buffer via copy_to_user */
    char ch = 0;
    int64_t rd = u_syscall3(SYS_READ, 0, (uint64_t)&ch, 1);
    if (rd == 1 && ch == 'K') {
        u_puts("RING3_READ: PASS\n");
    } else {
        u_puts("RING3_READ: FAIL\n");
        u_syscall3(SYS_EXIT, 4, 0, 0);
    }

    u_puts("RING3_INIT: PASS\n");
    run_ring3_shell();
    u_syscall3(SYS_EXIT, 0, 0, 0);

    for (;;) {
        __asm__ volatile ("pause");
    }
}
