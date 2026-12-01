/*
 * orion-run.c — Universal binary detector & sandboxed launcher for ORION Gaming OS
 *
 * Detects binary format by magic bytes (with extension disambiguation for ZIP
 * archives) and dispatches through orion-sandbox to the appropriate runtime:
 *   - Linux ELF / AppImage  (7F 45 4C 46)       -> native sandboxed execution
 *   - Windows PE .exe       (4D 5A)             -> umu-run / wine + DXVK/VKD3D
 *   - Windows .msi          (D0 CF 11 E0)       -> wine msiexec
 *   - Android .apk          (50 4B 03 04 + apk) -> waydroid container
 *   - PS3 .pkg              (7F 50 4B 47)       -> rpcs3 (Vulkan, legal/homebrew)
 *   - PS4 .pkg              (7F 43 4E 54)       -> shadps4 (Vulkan, legal/homebrew)
 *   - macOS .pkg / iOS .ipa                     -> clear unsupported diagnostic
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef enum {
    FMT_UNKNOWN = 0,
    FMT_LINUX_ELF,
    FMT_LINUX_APPIMAGE,
    FMT_WINDOWS_PE,
    FMT_WINDOWS_MSI,
    FMT_ANDROID_APK,
    FMT_PS3_PKG,
    FMT_PS4_PKG,
    FMT_RETRO_NES,
    FMT_RETRO_SNES,
    FMT_RETRO_GB,
    FMT_RETRO_GBA,
    FMT_RETRO_N64,
    FMT_RETRO_DISC,
    FMT_MACOS_PKG,
    FMT_IOS_IPA,
} binary_format_t;

static bool has_ext_ci(const char *path, const char *ext) {
    size_t plen = strlen(path);
    size_t elen = strlen(ext);
    if (plen < elen) return false;
    const char *p = path + (plen - elen);
    for (size_t i = 0; i < elen; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) {
            return false;
        }
    }
    return true;
}

static binary_format_t detect_format(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return FMT_UNKNOWN;

    uint8_t hdr[16] = {0};
    ssize_t n = read(fd, hdr, sizeof(hdr));
    close(fd);
    if (n < 2) return FMT_UNKNOWN;

    /* Linux ELF: 7F 'E' 'L' 'F' */
    if (n >= 4 && hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F') {
        /* AppImage Type 2 magic at offset 8: 'A' 'I' 0x02 */
        if (n >= 11 && hdr[8] == 'A' && hdr[9] == 'I' && hdr[10] == 0x02) {
            return FMT_LINUX_APPIMAGE;
        }
        return FMT_LINUX_ELF;
    }

    /* PS3 .pkg: 7F 'P' 'K' 'G' */
    if (n >= 4 && hdr[0] == 0x7F && hdr[1] == 'P' && hdr[2] == 'K' && hdr[3] == 'G') {
        return FMT_PS3_PKG;
    }

    /* PS4 .pkg: 7F 'C' 'N' 'T' */
    if (n >= 4 && hdr[0] == 0x7F && hdr[1] == 'C' && hdr[2] == 'N' && hdr[3] == 'T') {
        return FMT_PS4_PKG;
    }

    /* Windows PE (.exe / .dll): 'M' 'Z' */
    if (hdr[0] == 'M' && hdr[1] == 'Z') {
        return FMT_WINDOWS_PE;
    }

    /* Windows MSI (OLE Compound File): D0 CF 11 E0 */
    if (n >= 4 && hdr[0] == 0xD0 && hdr[1] == 0xCF && hdr[2] == 0x11 && hdr[3] == 0xE0 &&
        has_ext_ci(path, ".msi")) {
        return FMT_WINDOWS_MSI;
    }

    /* NES iNES header: 'N' 'E' 'S' 0x1A */
    if (n >= 4 && hdr[0] == 'N' && hdr[1] == 'E' && hdr[2] == 'S' && hdr[3] == 0x1A) {
        return FMT_RETRO_NES;
    }

    /* N64 big-endian .z64 header: 80 37 12 40 */
    if (n >= 4 && hdr[0] == 0x80 && hdr[1] == 0x37 && hdr[2] == 0x12 && hdr[3] == 0x40) {
        return FMT_RETRO_N64;
    }

    /* macOS .pkg (XAR archive): 'x' 'a' 'r' '!' */
    if (n >= 4 && hdr[0] == 'x' && hdr[1] == 'a' && hdr[2] == 'r' && hdr[3] == '!') {
        return FMT_MACOS_PKG;
    }

    /* ZIP-based mobile packages: 'P' 'K' 0x03 0x04 */
    if (n >= 4 && hdr[0] == 'P' && hdr[1] == 'K' && hdr[2] == 0x03 && hdr[3] == 0x04) {
        if (has_ext_ci(path, ".apk") || has_ext_ci(path, ".xapk")) {
            return FMT_ANDROID_APK;
        }
        if (has_ext_ci(path, ".ipa")) {
            return FMT_IOS_IPA;
        }
    }

    /* Extension-based retro/homebrew ROMs & disc images (for open-source libretro cores) */
    if (has_ext_ci(path, ".nes")) return FMT_RETRO_NES;
    if (has_ext_ci(path, ".sfc") || has_ext_ci(path, ".smc")) return FMT_RETRO_SNES;
    if (has_ext_ci(path, ".gb")  || has_ext_ci(path, ".gbc")) return FMT_RETRO_GB;
    if (has_ext_ci(path, ".gba")) return FMT_RETRO_GBA;
    if (has_ext_ci(path, ".z64") || has_ext_ci(path, ".n64") || has_ext_ci(path, ".v64")) {
        return FMT_RETRO_N64;
    }
    if (has_ext_ci(path, ".chd") || has_ext_ci(path, ".cue") || has_ext_ci(path, ".pbp")) {
        return FMT_RETRO_DISC;
    }

    return FMT_UNKNOWN;
}

static bool is_retro_format(binary_format_t fmt) {
    return fmt == FMT_RETRO_NES || fmt == FMT_RETRO_SNES ||
           fmt == FMT_RETRO_GB  || fmt == FMT_RETRO_GBA  ||
           fmt == FMT_RETRO_N64 || fmt == FMT_RETRO_DISC;
}

static const char *default_libretro_core(binary_format_t fmt) {
    switch (fmt) {
        case FMT_RETRO_NES:  return "/usr/lib/x86_64-linux-gnu/libretro/nestopia_libretro.so";
        case FMT_RETRO_SNES: return "/usr/lib/x86_64-linux-gnu/libretro/snes9x_libretro.so";
        case FMT_RETRO_GB:   return "/usr/lib/x86_64-linux-gnu/libretro/gambatte_libretro.so";
        case FMT_RETRO_GBA:  return "/usr/lib/x86_64-linux-gnu/libretro/mgba_libretro.so";
        case FMT_RETRO_N64:  return "/usr/lib/x86_64-linux-gnu/libretro/mupen64plus_next_libretro.so";
        case FMT_RETRO_DISC: return "/usr/lib/x86_64-linux-gnu/libretro/mednafen_psx_hw_libretro.so";
        default:             return NULL;
    }
}

static const char *format_name(binary_format_t fmt) {
    switch (fmt) {
        case FMT_LINUX_ELF:      return "linux-elf";
        case FMT_LINUX_APPIMAGE: return "linux-appimage";
        case FMT_WINDOWS_PE:     return "windows-pe";
        case FMT_WINDOWS_MSI:    return "windows-msi";
        case FMT_ANDROID_APK:    return "android-apk";
        case FMT_PS3_PKG:        return "ps3-pkg";
        case FMT_PS4_PKG:        return "ps4-pkg";
        case FMT_RETRO_NES:      return "retro-nes";
        case FMT_RETRO_SNES:     return "retro-snes";
        case FMT_RETRO_GB:       return "retro-gb";
        case FMT_RETRO_GBA:      return "retro-gba";
        case FMT_RETRO_N64:      return "retro-n64";
        case FMT_RETRO_DISC:     return "retro-disc";
        case FMT_MACOS_PKG:      return "macos-pkg";
        case FMT_IOS_IPA:        return "ios-ipa";
        default:                 return "unknown";
    }
}

static const char *backend_name(binary_format_t fmt) {
    switch (fmt) {
        case FMT_LINUX_ELF:      return "native";
        case FMT_LINUX_APPIMAGE: return "native-appimage";
        case FMT_WINDOWS_PE:     return "wine-proton";
        case FMT_WINDOWS_MSI:    return "wine-msiexec";
        case FMT_ANDROID_APK:    return "waydroid";
        case FMT_PS3_PKG:        return "rpcs3";
        case FMT_PS4_PKG:        return "shadps4";
        case FMT_RETRO_NES:
        case FMT_RETRO_SNES:
        case FMT_RETRO_GB:
        case FMT_RETRO_GBA:
        case FMT_RETRO_N64:
        case FMT_RETRO_DISC:     return "retroarch-libretro";
        case FMT_MACOS_PKG:      return "unsupported (macOS XAR/Metal)";
        case FMT_IOS_IPA:        return "unsupported (iOS Darwin/Metal/FairPlay)";
        default:                 return "unknown";
    }
}

static bool command_exists(const char *cmd) {
    const char *path_env = getenv("PATH");
    if (!path_env) return false;
    char *copy = strdup(path_env);
    if (!copy) return false;
    bool found = false;
    char *saveptr = NULL;
    for (char *dir = strtok_r(copy, ":", &saveptr); dir; dir = strtok_r(NULL, ":", &saveptr)) {
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir, cmd);
        if (access(full, X_OK) == 0) {
            found = true;
            break;
        }
    }
    free(copy);
    return found;
}

static void find_sandbox_bin(const char *argv0, char *out, size_t out_size) {
    char self_copy[PATH_MAX];
    snprintf(self_copy, sizeof(self_copy), "%s", argv0);
    char *dir = dirname(self_copy);
    snprintf(out, out_size, "%s/orion-sandbox", dir);
    if (access(out, X_OK) == 0) {
        return;
    }
    snprintf(out, out_size, "orion-sandbox");
}

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [OPTIONS] <file> [-- game-args...]\n"
        "\n"
        "Options:\n"
        "  --inspect               Detect format and backend, then exit\n"
        "  --dry-run               Print the sandboxed launch command without running\n"
        "  --save-dir <dir>        Writable save/data directory (default: /tmp/orion-save)\n"
        "  --workspace <dir>       Isolated Quarantine Workspace (fake HOME + isolated tmp/saves)\n"
        "  --allow-net             Grant network access (denied by default)\n"
        "  --trust <level>         official | drm-free | consented-quarantine | untrusted\n"
        "  --runtime <name>        Select runtime from /var/lib/orion/runtimes/<name>\n"
        "  --core <path>           Override libretro core .so for retro/homebrew titles\n",
        prog);
}

static void setup_shader_caches(const char *save_dir) {
    char base[PATH_MAX + 64], mesa[PATH_MAX + 64], dxvk[PATH_MAX + 64],
         vkd3d[PATH_MAX + 64], gl[PATH_MAX + 64];
    snprintf(base,  sizeof(base),  "%s/shader-cache",       save_dir);
    snprintf(mesa,  sizeof(mesa),  "%s/shader-cache/mesa",  save_dir);
    snprintf(dxvk,  sizeof(dxvk),  "%s/shader-cache/dxvk",  save_dir);
    snprintf(vkd3d, sizeof(vkd3d), "%s/shader-cache/vkd3d", save_dir);
    snprintf(gl,    sizeof(gl),    "%s/shader-cache/gl",    save_dir);
    mkdir(base,  0700);
    mkdir(mesa,  0700);
    mkdir(dxvk,  0700);
    mkdir(vkd3d, 0700);
    mkdir(gl,    0700);
    setenv("MESA_SHADER_CACHE_DIR", mesa, 0);
    setenv("DXVK_STATE_CACHE_PATH", dxvk, 0);
    setenv("VKD3D_SHADER_CACHE_PATH", vkd3d, 0);
    setenv("__GL_SHADER_DISK_CACHE", "1", 0);
    setenv("__GL_SHADER_DISK_CACHE_SKIP_CLEANUP", "1", 0);
    setenv("__GL_SHADER_DISK_CACHE_PATH", gl, 0);
}

/* Auto-detect discrete GPU (NVIDIA 0x10de or AMD 0x1002) and enable PRIME offload */
static const char *setup_dgpu_offload(void) {
    const char *override = getenv("ORION_GPU_MODE");
    if (override && strcmp(override, "igpu") == 0) {
        return "igpu";
    }

    bool has_nvidia = false;
    bool has_amd = false;
    DIR *d = opendir("/sys/bus/pci/devices");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char path[PATH_MAX], buf[32];
            snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/class", ent->d_name);
            int fd = open(path, O_RDONLY);
            if (fd < 0) continue;
            ssize_t n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n <= 0) continue;
            buf[n] = '\0';
            /* PCI class 0x03xxxx = Display controller (VGA / 3D) */
            if (strncmp(buf, "0x03", 4) != 0) continue;

            snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/vendor", ent->d_name);
            fd = open(path, O_RDONLY);
            if (fd < 0) continue;
            n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n <= 0) continue;
            buf[n] = '\0';
            if (strncmp(buf, "0x10de", 6) == 0) has_nvidia = true;
            else if (strncmp(buf, "0x1002", 6) == 0) has_amd = true;
        }
        closedir(d);
    }

    if (has_nvidia) {
        /* Only pin NVIDIA proprietary PRIME offload when /dev/nvidia0 is actually loaded! */
        if (access("/dev/nvidia0", F_OK) == 0) {
            const char *nv_icd = NULL;
            if (access("/usr/share/vulkan/icd.d/nvidia_icd.json", F_OK) == 0) {
                nv_icd = "/usr/share/vulkan/icd.d/nvidia_icd.json";
            } else if (access("/etc/vulkan/icd.d/nvidia_icd.json", F_OK) == 0) {
                nv_icd = "/etc/vulkan/icd.d/nvidia_icd.json";
            }
            setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 0);
            setenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 0);
            setenv("__VK_LAYER_NV_optimus", "NVIDIA_only", 0);
            setenv("DRI_PRIME", "1", 0);
            if (nv_icd) {
                setenv("VK_DRIVER_FILES", nv_icd, 0);
                setenv("VK_ICD_FILENAMES", nv_icd, 0);
            }
            return "nvidia-prime";
        }
        setenv("DRI_PRIME", "1", 0);
        return "nvidia-nvk-prime";
    }
    if (has_amd) {
        setenv("DRI_PRIME", "1", 0);
        return "amd-prime";
    }
    return "default";
}

/* Auto-install DXVK (DX9-11 -> Vulkan) into isolated Wine prefix on first launch */
static void ensure_dxvk_in_prefix(const char *wineprefix) {
    char marker[PATH_MAX + 96];
    snprintf(marker, sizeof(marker), "%s/.orion_dxvk_ok", wineprefix);
    if (access(marker, F_OK) == 0) return;
    if (!command_exists("dxvk-setup")) return;

    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execlp("dxvk-setup", "dxvk-setup", "i", "-s", "-y", (char *)NULL);
        _exit(127);
    } else if (pid > 0) {
        int status = 0;
        waitpid(pid, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            int fd = open(marker, O_CREAT | O_WRONLY, 0600);
            if (fd >= 0) close(fd);
        }
    }
}

static bool resolve_custom_runtime(const char *runtime_name, char *bin_out, size_t bin_sz,
                                   char *dir_out, size_t dir_sz) {
    const char *rt_root = getenv("ORION_RUNTIMES_DIR");
    if (!rt_root || !rt_root[0]) rt_root = "/var/lib/orion/runtimes";
    snprintf(dir_out, dir_sz, "%s/%s", rt_root, runtime_name);

    const char *candidates[] = { "bin/wine", "files/bin/wine", "proton", "bin/umu-run", NULL };
    for (int i = 0; candidates[i]; i++) {
        snprintf(bin_out, bin_sz, "%s/%s", dir_out, candidates[i]);
        if (access(bin_out, X_OK) == 0) {
            return true;
        }
    }
    return false;
}

int main(int argc, char *argv[]) {
    bool inspect = false;
    bool dry_run = false;
    bool allow_net = false;
    const char *save_dir = "/tmp/orion-save";
    const char *workspace = NULL;
    const char *trust = "drm-free";
    const char *runtime_name = getenv("ORION_RUNTIME");
    const char *retro_core = getenv("ORION_RETRO_CORE");
    const char *target = NULL;
    int extra_idx = argc;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            extra_idx = i + 1;
            break;
        } else if (strcmp(argv[i], "--inspect") == 0) {
            inspect = true;
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            dry_run = true;
        } else if (strcmp(argv[i], "--allow-net") == 0) {
            allow_net = true;
        } else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) {
            save_dir = argv[++i];
        } else if (strcmp(argv[i], "--workspace") == 0 && i + 1 < argc) {
            workspace = argv[++i];
        } else if (strcmp(argv[i], "--trust") == 0 && i + 1 < argc) {
            trust = argv[++i];
        } else if (strcmp(argv[i], "--runtime") == 0 && i + 1 < argc) {
            runtime_name = argv[++i];
        } else if (strcmp(argv[i], "--core") == 0 && i + 1 < argc) {
            retro_core = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (!target) {
            target = argv[i];
        } else {
            extra_idx = i;
            break;
        }
    }

    if (!target) {
        usage(argv[0]);
        return 2;
    }

    char abs_target[PATH_MAX];
    if (!realpath(target, abs_target)) {
        fprintf(stderr, "[orion-run] ERROR: cannot access '%s': %s\n", target, strerror(errno));
        return 1;
    }

    binary_format_t fmt = detect_format(abs_target);
    if (inspect) {
        printf("file=%s\nformat=%s\nbackend=%s\n",
               abs_target, format_name(fmt), backend_name(fmt));
        return (fmt == FMT_UNKNOWN) ? 1 : 0;
    }

    if (fmt == FMT_IOS_IPA || fmt == FMT_MACOS_PKG || fmt == FMT_UNKNOWN) {
        fprintf(stderr, "[orion-run] Unsupported format '%s' (%s) for '%s'\n",
                format_name(fmt), backend_name(fmt), abs_target);
        return 3;
    }

    /* Resolve game_dir from target parent directory */
    char target_copy[PATH_MAX];
    snprintf(target_copy, sizeof(target_copy), "%s", abs_target);
    char *game_dir = dirname(target_copy);

    /* If a Quarantine Workspace is specified, house all mutable state inside it */
    char ws_saves[PATH_MAX + 16];
    if (workspace && workspace[0]) {
        mkdir(workspace, 0700);
        snprintf(ws_saves, sizeof(ws_saves), "%s/saves", workspace);
        mkdir(ws_saves, 0700);
        save_dir = ws_saves;
    }

    /* Ensure save_dir exists, isolate per-game shader caches & enable dGPU PRIME offload */
    mkdir(save_dir, 0700);
    setup_shader_caches(save_dir);
    const char *gpu_mode = setup_dgpu_offload();

    /* Isolate Wine prefix & temp dir inside save_dir + enable NTSYNC/Esync/Fsync/DXVK */
    if (fmt == FMT_WINDOWS_PE || fmt == FMT_WINDOWS_MSI) {
        char wineprefix[PATH_MAX + 64];
        char winetmp[PATH_MAX + 64];
        snprintf(wineprefix, sizeof(wineprefix), "%s/wineprefix", save_dir);
        snprintf(winetmp, sizeof(winetmp), "%s/tmp", save_dir);
        mkdir(wineprefix, 0700);
        mkdir(winetmp, 0700);
        setenv("WINEPREFIX", wineprefix, 0);
        setenv("TMPDIR", winetmp, 1);
        setenv("WINEDEBUG", "-all", 0);
        setenv("WINEDLLOVERRIDES", "d3d11,dxgi,d3d10core,d3d9=n,b", 0);
        setenv("PROTON_USE_NTSYNC", "1", 0);
        setenv("WINEESYNC", "1", 0);
        setenv("WINEFSYNC", "1", 0);
        setenv("DXVK_ASYNC", "1", 0);
        setenv("DXVK_LOG_LEVEL", "error", 0);
        setenv("DXVK_LOG_PATH", "none", 0);
        setenv("DXVK_CONFIG", "d3d11.maxFrameLatency = 1", 0);
        if (!dry_run) {
            ensure_dxvk_in_prefix(wineprefix);
        }
    }

    char custom_rt_bin[PATH_MAX] = {0};
    char custom_rt_dir[PATH_MAX] = {0};
    bool has_custom_rt = false;
    if (runtime_name && runtime_name[0]) {
        has_custom_rt = resolve_custom_runtime(runtime_name, custom_rt_bin, sizeof(custom_rt_bin),
                                               custom_rt_dir, sizeof(custom_rt_dir));
        if (!has_custom_rt) {
            fprintf(stderr, "[orion-run] ERROR: runtime '%s' not found under %s\n",
                    runtime_name,
                    getenv("ORION_RUNTIMES_DIR") ? getenv("ORION_RUNTIMES_DIR") : "/var/lib/orion/runtimes");
            return 4;
        }
    }

    char sandbox_bin[PATH_MAX];
    find_sandbox_bin(argv[0], sandbox_bin, sizeof(sandbox_bin));

    /* Build command array */
    char *cmd[128];
    int c = 0;

    if (fmt == FMT_ANDROID_APK) {
        /* Waydroid runs inside its own isolated Android container */
        cmd[c++] = "waydroid";
        cmd[c++] = "app";
        cmd[c++] = "install";
        cmd[c++] = abs_target;
    } else {
        cmd[c++] = sandbox_bin;
        cmd[c++] = "--game-dir";
        cmd[c++] = game_dir;
        cmd[c++] = "--save-dir";
        cmd[c++] = (char *)save_dir;
        if (workspace && workspace[0]) {
            cmd[c++] = "--workspace";
            cmd[c++] = (char *)workspace;
        }
        cmd[c++] = "--trust";
        cmd[c++] = (char *)trust;
        if (allow_net) {
            cmd[c++] = "--allow-net";
        }
        if (has_custom_rt) {
            cmd[c++] = "--allow-ro";
            cmd[c++] = custom_rt_dir;
        }
        cmd[c++] = "--";

        switch (fmt) {
            case FMT_LINUX_ELF:
            case FMT_LINUX_APPIMAGE:
                cmd[c++] = abs_target;
                break;
            case FMT_WINDOWS_PE:
                if (has_custom_rt) {
                    cmd[c++] = custom_rt_bin;
                } else if (command_exists("umu-run")) {
                    cmd[c++] = "umu-run";
                } else {
                    cmd[c++] = "wine";
                }
                cmd[c++] = abs_target;
                break;
            case FMT_WINDOWS_MSI:
                cmd[c++] = "wine";
                cmd[c++] = "msiexec";
                cmd[c++] = "/i";
                cmd[c++] = abs_target;
                break;
            case FMT_PS3_PKG:
                cmd[c++] = "rpcs3";
                cmd[c++] = abs_target;
                break;
            case FMT_PS4_PKG:
                cmd[c++] = "shadps4";
                cmd[c++] = abs_target;
                break;
            default:
                if (is_retro_format(fmt)) {
                    const char *core = (retro_core && retro_core[0]) ? retro_core : default_libretro_core(fmt);
                    cmd[c++] = "retroarch";
                    cmd[c++] = "-L";
                    cmd[c++] = (char *)core;
                    cmd[c++] = abs_target;
                    break;
                }
                return 3;
        }
    }

    for (int i = extra_idx; i < argc && c < 126; i++) {
        cmd[c++] = argv[i];
    }
    cmd[c] = NULL;

    if (dry_run) {
        printf("format=%s backend=%s gpu=%s cmd=", format_name(fmt), backend_name(fmt), gpu_mode);
        for (int i = 0; i < c; i++) {
            printf("%s%s", i ? " " : "", cmd[i]);
        }
        printf("\n");
        return 0;
    }

    execvp(cmd[0], cmd);
    fprintf(stderr, "[orion-run] ERROR: failed to launch '%s': %s\n", cmd[0], strerror(errno));
    return 127;
}
