/*
 * orion-sandbox.c — Capability-based game sandbox for ORION Gaming OS
 *
 * Enforces docs/gaming/game-sandbox.md using Linux kernel primitives:
 *   - User + Network namespaces (network denied by default; --allow-net opts in)
 *   - PR_SET_NO_NEW_PRIVS (blocks SUID / privilege escalation)
 *   - Landlock LSM filesystem isolation:
 *       * Read-only:  game install dir + system runtime dirs (/usr, /lib, /lib64, /bin, /etc)
 *       * Read-write: game save dir + /tmp + approved device nodes (/dev/null, /dev/dri, /dev/ntsync)
 *       * Denied:     everything else (including $HOME and other users' data)
 *   - Trust levels: official | drm-free | untrusted (displays warning)
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif
#ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#endif

static inline int sys_landlock_create_ruleset(
    const struct landlock_ruleset_attr *attr, size_t size, uint32_t flags) {
    return (int)syscall(__NR_landlock_create_ruleset, attr, size, flags);
}

static inline int sys_landlock_add_rule(
    int ruleset_fd, enum landlock_rule_type rule_type,
    const void *rule_attr, uint32_t flags) {
    return (int)syscall(__NR_landlock_add_rule, ruleset_fd, rule_type, rule_attr, flags);
}

static inline int sys_landlock_restrict_self(int ruleset_fd, uint32_t flags) {
    return (int)syscall(__NR_landlock_restrict_self, ruleset_fd, flags);
}

static int add_landlock_path(int ruleset_fd, const char *path, uint64_t access) {
    int fd = open(path, O_PATH | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) {
            return 0; /* Optional system path not present */
        }
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) < 0) {
        close(fd);
        return -1;
    }

    /* Files only accept a subset of directory access flags */
    uint64_t effective = access;
    if (!S_ISDIR(st.st_mode)) {
        effective &= (LANDLOCK_ACCESS_FS_EXECUTE |
                      LANDLOCK_ACCESS_FS_WRITE_FILE |
                      LANDLOCK_ACCESS_FS_READ_FILE |
                      LANDLOCK_ACCESS_FS_TRUNCATE);
    }

    struct landlock_path_beneath_attr attr = {
        .allowed_access = effective,
        .parent_fd = fd,
    };

    int rc = sys_landlock_add_rule(ruleset_fd, LANDLOCK_RULE_PATH_BENEATH, &attr, 0);
    close(fd);
    return rc;
}

static int setup_landlock(const char *game_dir, const char *save_dir,
                          const char *extra_ro[], int extra_ro_count,
                          const char *extra_rw[], int extra_rw_count) {
    int abi = sys_landlock_create_ruleset(NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (abi < 0) {
        fprintf(stderr, "[orion-sandbox] WARN: Landlock unavailable (%s)\n", strerror(errno));
        return -1;
    }

    uint64_t ro_access =
        LANDLOCK_ACCESS_FS_EXECUTE |
        LANDLOCK_ACCESS_FS_READ_FILE |
        LANDLOCK_ACCESS_FS_READ_DIR;

    uint64_t rw_access =
        ro_access |
        LANDLOCK_ACCESS_FS_WRITE_FILE |
        LANDLOCK_ACCESS_FS_REMOVE_DIR |
        LANDLOCK_ACCESS_FS_REMOVE_FILE |
        LANDLOCK_ACCESS_FS_MAKE_CHAR |
        LANDLOCK_ACCESS_FS_MAKE_DIR |
        LANDLOCK_ACCESS_FS_MAKE_REG |
        LANDLOCK_ACCESS_FS_MAKE_SOCK |
        LANDLOCK_ACCESS_FS_MAKE_FIFO |
        LANDLOCK_ACCESS_FS_MAKE_BLOCK |
        LANDLOCK_ACCESS_FS_MAKE_SYM;

    if (abi >= 3) {
        rw_access |= LANDLOCK_ACCESS_FS_TRUNCATE;
    }

    struct landlock_ruleset_attr ruleset_attr = {
        .handled_access_fs = rw_access,
    };

    int ruleset_fd = sys_landlock_create_ruleset(&ruleset_attr, sizeof(ruleset_attr), 0);
    if (ruleset_fd < 0) {
        perror("[orion-sandbox] landlock_create_ruleset");
        return -1;
    }

    /* Read-only system runtime paths */
    const char *sys_ro[] = {
        "/bin", "/sbin", "/usr", "/lib", "/lib64", "/etc", "/proc", "/sys",
        NULL
    };
    for (int i = 0; sys_ro[i]; i++) {
        add_landlock_path(ruleset_fd, sys_ro[i], ro_access);
    }

    /* Approved device nodes & display/audio runtime sockets */
    const char *dev_rw[] = {
        "/dev/null", "/dev/zero", "/dev/random", "/dev/urandom",
        "/dev/tty", "/dev/dri", "/dev/snd", "/dev/input", "/dev/ntsync",
        "/dev/nvidia0", "/dev/nvidia1", "/dev/nvidiactl",
        "/dev/nvidia-modeset", "/dev/nvidia-uvm", "/dev/nvidia-uvm-tools",
        "/dev/nvidia-caps",
        "/dev/shm", "/tmp/.X11-unix",
        NULL
    };
    for (int i = 0; dev_rw[i]; i++) {
        add_landlock_path(ruleset_fd, dev_rw[i], rw_access);
    }

    /* Allow ONLY specific Wayland & PipeWire/Pulse audio sockets (never all of XDG_RUNTIME_DIR,
     * which contains D-Bus, systemd/private, SSH/GPG agent sockets!) */
    const char *xdg_rt = getenv("XDG_RUNTIME_DIR");
    if (xdg_rt && xdg_rt[0] == '/') {
        char sock[PATH_MAX];
        const char *wl = getenv("WAYLAND_DISPLAY");
        if (!wl || !wl[0]) wl = "wayland-0";
        snprintf(sock, sizeof(sock), "%s/%s", xdg_rt, wl);
        add_landlock_path(ruleset_fd, sock, rw_access);

        const char *audio_socks[] = { "pipewire-0", "pulse/native", NULL };
        for (int i = 0; audio_socks[i]; i++) {
            snprintf(sock, sizeof(sock), "%s/%s", xdg_rt, audio_socks[i]);
            add_landlock_path(ruleset_fd, sock, rw_access);
        }
    }

    /* Allow Wine server socket dir (/tmp/.wine-<uid>) without exposing all of /tmp */
    char wine_sock_dir[64];
    snprintf(wine_sock_dir, sizeof(wine_sock_dir), "/tmp/.wine-%u", (unsigned)getuid());
    mkdir(wine_sock_dir, 0700);
    add_landlock_path(ruleset_fd, wine_sock_dir, rw_access);

    if (game_dir && add_landlock_path(ruleset_fd, game_dir, ro_access) < 0) {
        fprintf(stderr, "[orion-sandbox] ERROR: cannot allow game dir '%s': %s\n",
                game_dir, strerror(errno));
        close(ruleset_fd);
        return -1;
    }

    if (save_dir && add_landlock_path(ruleset_fd, save_dir, rw_access) < 0) {
        fprintf(stderr, "[orion-sandbox] ERROR: cannot allow save dir '%s': %s\n",
                save_dir, strerror(errno));
        close(ruleset_fd);
        return -1;
    }

    for (int i = 0; i < extra_ro_count; i++) {
        add_landlock_path(ruleset_fd, extra_ro[i], ro_access);
    }
    for (int i = 0; i < extra_rw_count; i++) {
        add_landlock_path(ruleset_fd, extra_rw[i], rw_access);
    }

    if (sys_landlock_restrict_self(ruleset_fd, 0) < 0) {
        perror("[orion-sandbox] landlock_restrict_self");
        close(ruleset_fd);
        return -1;
    }

    close(ruleset_fd);
    return 0;
}

static void write_id_map(const char *path, uid_t id) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "%u %u 1\n", id, id);
    if (n > 0) {
        ssize_t ignored = write(fd, buf, (size_t)n);
        (void)ignored;
    }
    close(fd);
}

static int isolate_network(void) {
    uid_t uid = getuid();
    gid_t gid = getgid();

    if (unshare(CLONE_NEWUSER | CLONE_NEWNET | CLONE_NEWIPC | CLONE_NEWUTS) < 0) {
        if (unshare(CLONE_NEWUSER | CLONE_NEWNET) < 0) {
            return -1;
        }
    }

    int fd = open("/proc/self/setgroups", O_WRONLY);
    if (fd >= 0) {
        ssize_t ignored = write(fd, "deny\n", 5);
        (void)ignored;
        close(fd);
    }
    write_id_map("/proc/self/uid_map", uid);
    write_id_map("/proc/self/gid_map", gid);
    return 0;
}

static int setup_seccomp_bpf(void) {
#if defined(__x86_64__)
    const int blocked_syscalls[] = {
        /* Kernel modules & kexec */
        __NR_init_module,
        __NR_finit_module,
        __NR_delete_module,
        __NR_kexec_load,
        __NR_kexec_file_load,
        /* Direct hardware I/O & system power */
        __NR_iopl,
        __NR_ioperm,
        __NR_reboot,
        /* Filesystem / mount / swap manipulation */
        __NR_mount,
        __NR_umount2,
        __NR_pivot_root,
        __NR_chroot,
        __NR_swapon,
        __NR_swapoff,
        /* Cross-process memory inspection */
        __NR_ptrace,
        __NR_process_vm_readv,
        __NR_process_vm_writev,
        /* BPF, kernel keyring & namespace manipulation */
        __NR_bpf,
        __NR_add_key,
        __NR_request_key,
        __NR_keyctl,
        __NR_unshare,
        __NR_setns,
    };

    const int blocked_i386[] = {
        21,  /* mount */
        26,  /* ptrace */
        52,  /* umount2 */
        61,  /* chroot */
        87,  /* swapon */
        88,  /* reboot */
        101, /* ioperm */
        110, /* iopl */
        115, /* swapoff */
        128, /* init_module */
        129, /* delete_module */
        217, /* pivot_root */
        283, /* kexec_load */
        286, /* add_key */
        287, /* request_key */
        288, /* keyctl */
        310, /* unshare */
        346, /* setns */
        347, /* process_vm_readv */
        348, /* process_vm_writev */
        350, /* finit_module */
        357, /* bpf */
    };

    const size_t n_blocked = sizeof(blocked_syscalls) / sizeof(blocked_syscalls[0]);
    const size_t n_i386    = sizeof(blocked_i386) / sizeof(blocked_i386[0]);
    struct sock_filter filter[128];
    size_t idx = 0;

    /* Load syscall architecture */
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                                                 offsetof(struct seccomp_data, arch));
    /* If x86_64, jump to x86_64 denylist (skip 2 instructions: i386 check + kill) */
    filter[idx++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
                                                 AUDIT_ARCH_X86_64, 2, 0);
    /* If i386 compat (Wine WoW64 / 32-bit games), jump to i386 denylist */
    filter[idx++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
                                                 AUDIT_ARCH_I386,
                                                 (uint8_t)(n_blocked + 3), 0);
    /* Kill unknown architectures */
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);

    /* --- x86_64 denylist --- */
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                                                 offsetof(struct seccomp_data, nr));
    for (size_t i = 0; i < n_blocked; i++) {
        uint8_t jump_to_deny = (uint8_t)((n_blocked - i) + n_i386 + 2);
        filter[idx++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
                                                     (uint32_t)blocked_syscalls[i],
                                                     jump_to_deny, 0);
    }
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);

    /* --- i386 denylist (closes int 0x80 bypass while allowing Wine WoW64) --- */
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                                                 offsetof(struct seccomp_data, nr));
    for (size_t i = 0; i < n_i386; i++) {
        uint8_t jump_to_deny = (uint8_t)(n_i386 - i);
        filter[idx++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K,
                                                     (uint32_t)blocked_i386[i],
                                                     jump_to_deny, 0);
    }
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);

    /* Shared deny target */
    filter[idx++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K,
                                                 SECCOMP_RET_ERRNO | (EPERM & SECCOMP_RET_DATA));

    struct sock_fprog prog = {
        .len = (unsigned short)idx,
        .filter = filter,
    };

    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) < 0) {
        perror("[orion-sandbox] prctl(PR_SET_SECCOMP)");
        return -1;
    }
    return 0;
#else
    return 0;
#endif
}

static void setup_workspace_env(const char *ws) {
    char p[PATH_MAX + 64];
    mkdir(ws, 0700);
    snprintf(p, sizeof(p), "%s/home", ws);              mkdir(p, 0700);
    setenv("HOME", p, 1);
    snprintf(p, sizeof(p), "%s/home/.config", ws);      mkdir(p, 0700);
    setenv("XDG_CONFIG_HOME", p, 1);
    snprintf(p, sizeof(p), "%s/home/.local", ws);       mkdir(p, 0700);
    snprintf(p, sizeof(p), "%s/home/.local/share", ws); mkdir(p, 0700);
    setenv("XDG_DATA_HOME", p, 1);
    snprintf(p, sizeof(p), "%s/home/.cache", ws);       mkdir(p, 0700);
    setenv("XDG_CACHE_HOME", p, 1);
    snprintf(p, sizeof(p), "%s/tmp", ws);               mkdir(p, 0700);
    setenv("TMPDIR", p, 1);
    snprintf(p, sizeof(p), "%s/saves", ws);             mkdir(p, 0700);
}

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [OPTIONS] -- <command> [args...]\n"
        "\n"
        "Options:\n"
        "  --game-dir <dir>        Game install directory (read-only)\n"
        "  --save-dir <dir>        Game save directory (read-write)\n"
        "  --workspace <dir>       Dedicated Quarantine Workspace (fake HOME + isolated tmp/saves)\n"
        "  --allow-ro <path>       Additional user-approved read-only path\n"
        "  --allow-rw <path>       Additional user-approved read-write path\n"
        "  --allow-net             Grant network access (denied by default)\n"
        "  --trust <level>         official | drm-free | consented-quarantine | untrusted\n"
        "  --verbose               Print active sandbox policy\n",
        prog);
}

int main(int argc, char *argv[]) {
    const char *game_dir = NULL;
    const char *save_dir = NULL;
    const char *workspace = NULL;
    const char *trust = "drm-free";
    const char *extra_ro[32];
    const char *extra_rw[32];
    int extra_ro_count = 0;
    int extra_rw_count = 0;
    bool allow_net = false;
    bool verbose = false;
    int cmd_idx = -1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            cmd_idx = i + 1;
            break;
        } else if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) {
            game_dir = argv[++i];
        } else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) {
            save_dir = argv[++i];
        } else if (strcmp(argv[i], "--workspace") == 0 && i + 1 < argc) {
            workspace = argv[++i];
        } else if (strcmp(argv[i], "--allow-ro") == 0 && i + 1 < argc && extra_ro_count < 32) {
            extra_ro[extra_ro_count++] = argv[++i];
        } else if (strcmp(argv[i], "--allow-rw") == 0 && i + 1 < argc && extra_rw_count < 32) {
            extra_rw[extra_rw_count++] = argv[++i];
        } else if (strcmp(argv[i], "--allow-net") == 0) {
            allow_net = true;
        } else if (strcmp(argv[i], "--trust") == 0 && i + 1 < argc) {
            trust = argv[++i];
        } else if (strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "[orion-sandbox] Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (cmd_idx < 0 || cmd_idx >= argc) {
        usage(argv[0]);
        return 2;
    }

    bool is_quarantined = (strcmp(trust, "untrusted") == 0 ||
                           strcmp(trust, "consented-quarantine") == 0);
    if (is_quarantined) {
        fprintf(stderr,
            "[orion-sandbox] WARNING: Running %s binary in restricted Quarantine Workspace "
            "(network forced OFF, real $HOME & host filesystem blocked).\n",
            strcmp(trust, "untrusted") == 0 ? "UNTRUSTED" : "CONSENTED-QUARANTINE");
        allow_net = false;
    }

    if (workspace) {
        setup_workspace_env(workspace);
        if (extra_rw_count < 32) {
            extra_rw[extra_rw_count++] = workspace;
        }
    }

    if (verbose) {
        fprintf(stderr, "[orion-sandbox] trust=%s net=%s game_dir=%s save_dir=%s workspace=%s\n",
                trust, allow_net ? "allowed" : "denied",
                game_dir ? game_dir : "(none)",
                save_dir ? save_dir : "(none)",
                workspace ? workspace : "(none)");
    }

    /* 1. Isolate network by default (fail closed for untrusted / quarantined binaries!) */
    if (!allow_net) {
        if (isolate_network() < 0) {
            const char *allow_degraded = getenv("ORION_ALLOW_DEGRADED_NETNS");
            if (is_quarantined && !(allow_degraded && strcmp(allow_degraded, "1") == 0)) {
                fprintf(stderr,
                    "[orion-sandbox] ERROR: refusing to run UNTRUSTED/QUARANTINED binary without network isolation (%s)\n",
                    strerror(errno));
                return 1;
            }
            fprintf(stderr, "[orion-sandbox] WARN: network namespace isolation unavailable (%s)\n",
                    strerror(errno));
        }
    }

    /* 2. Block privilege escalation */
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) {
        perror("[orion-sandbox] prctl(PR_SET_NO_NEW_PRIVS)");
        return 1;
    }

    /* 3. Enforce Landlock filesystem sandbox */
    if (setup_landlock(game_dir, save_dir, extra_ro, extra_ro_count,
                       extra_rw, extra_rw_count) < 0) {
        fprintf(stderr, "[orion-sandbox] ERROR: failed to apply Landlock sandbox\n");
        return 1;
    }

    /* 4. Enforce seccomp-bpf syscall filter */
    if (setup_seccomp_bpf() < 0) {
        fprintf(stderr, "[orion-sandbox] ERROR: failed to apply seccomp-bpf filter\n");
        return 1;
    }

    /* 5. Run from game_dir so relative assets/DLLs resolve, then execute */
    if (game_dir && chdir(game_dir) < 0) {
        fprintf(stderr, "[orion-sandbox] WARN: chdir('%s') failed: %s\n",
                game_dir, strerror(errno));
    }
    execvp(argv[cmd_idx], &argv[cmd_idx]);
    fprintf(stderr, "[orion-sandbox] ERROR: execvp('%s') failed: %s\n",
            argv[cmd_idx], strerror(errno));
    return 127;
}
