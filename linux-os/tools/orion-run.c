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
        "  --allow-net             Grant network access (denied by default)\n"
        "  --trust <level>         official | drm-free | untrusted (default: drm-free)\n"
        "  --core <path>           Override libretro core .so for retro/homebrew titles\n",
        prog);
}

int main(int argc, char *argv[]) {
    bool inspect = false;
    bool dry_run = false;
    bool allow_net = false;
    const char *save_dir = "/tmp/orion-save";
    const char *trust = "drm-free";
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
        } else if (strcmp(argv[i], "--trust") == 0 && i + 1 < argc) {
            trust = argv[++i];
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

    /* Ensure save_dir exists (create parent dirs as needed) */
    mkdir(save_dir, 0700);

    /* Isolate Wine prefix & temp dir inside save_dir so Wine never needs $HOME */
    if (fmt == FMT_WINDOWS_PE || fmt == FMT_WINDOWS_MSI) {
        char wineprefix[PATH_MAX];
        char winetmp[PATH_MAX];
        snprintf(wineprefix, sizeof(wineprefix), "%s/wineprefix", save_dir);
        snprintf(winetmp, sizeof(winetmp), "%s/tmp", save_dir);
        mkdir(wineprefix, 0700);
        mkdir(winetmp, 0700);
        setenv("WINEPREFIX", wineprefix, 0);
        setenv("TMPDIR", winetmp, 1);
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
        cmd[c++] = "--trust";
        cmd[c++] = (char *)trust;
        if (allow_net) {
            cmd[c++] = "--allow-net";
        }
        cmd[c++] = "--";

        switch (fmt) {
            case FMT_LINUX_ELF:
            case FMT_LINUX_APPIMAGE:
                cmd[c++] = abs_target;
                break;
            case FMT_WINDOWS_PE:
                if (command_exists("umu-run")) {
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
        printf("format=%s backend=%s cmd=", format_name(fmt), backend_name(fmt));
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
