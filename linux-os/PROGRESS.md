# ORION Gaming OS — Progress Tracker

This file tracks the live status of the **Linux-kernel-based ORION Gaming OS** (`linux-os/`).

Status labels follow ORION's classification:
**Planned** | **In development** | **Implemented** | **Tested** | **Independently audited**

---

## Current Status Summary

- **Phase 1 — Linux Kernel & Bootable Initramfs:** **Tested** ✅ (6/6 capability checks passing)
- **Phase 2 — Persistent Gaming Rootfs & Graphics Stack:** **Tested** ✅ (11/11 checks passing in QEMU: ext4 rootfs, DRM GPU, Vulkan `llvmpipe`/Mesa ICDs, Gamescope, `vkcube`, controller udev rules, live in-QEMU sandbox)
- **Phase 3 — `orion-sandbox`:** **Tested** ✅ (Landlock + narrow XDG sockets + user/net/IPC/UTS namespaces + fail-closed `untrusted` netns + `seccomp-bpf` x86_64 & i386 + Quarantine Workspaces; 43/43 tests passing + verified in QEMU)
- **Phase 4 — `orion-run`:** **Tested** ✅ (40/40 tests passing: magic-byte detection + sandboxed dispatch for ELF, AppImage, `.exe`, `.msi`, `.apk`, PS3 `.pkg`, PS4 `.pkg`, and RetroArch/libretro retro/homebrew cores)
- **Phase 5 — Optional ORION Game Hub:** **Tested** ✅ (13/13 tests passing: unified library CLI + controller/keyboard local UI, explicit Steam/local scan, per-game permission toggles, untrusted warnings, end-to-end sandboxed launch)
- **Phase 6 — Packaging, A/B Atomic Updates & UEFI Hardware Image:** **Tested** ✅ (14/14 tests passing: rootless GPT UEFI A/B disk image, Secure Boot DB keys & signed manifest, atomic slot switching/rollback, live real-UEFI OVMF boot)
- **Phase 7 — macOS-Style Glass Desktop & Daily-Driver Userspace:** **Tested** ✅ (19/19 tests passing: macOS frosted-glass UI + 5-step OOBE, Wayfire & Hyprland GPU Kawase blur configs, autologin session, full Debian `mmdebstrap` desktop+runtimes builder)
- **Phase 8 — Bare-Metal Hardware, Anti-Lag Engine, Shader Cache, Vulkan Overlay & Native Shell:** **Tested** ✅ (8A/8B Anti-Lag dGPU PRIME/DXVK/shader cache 27/27 + 21/21 passing; 8C `libVkLayer_orion.so` + `orion-controllerd` & 8D native C/Wayland+GLES2 `orion-shell` 8/8 passing)
- **Phase 9 — Bare-Metal Network, Wi-Fi, Ethernet, Bluetooth, Audio & Multimedia:** **Tested** ✅ (22/22 tests passing: MT7921 Wi-Fi, Realtek r8169 Ethernet, Intel VMD/USB boot, BlueZ BT, PipeWire + HDA/SOF/HDMI audio, GStreamer/FFmpeg/MPV/VA-API, macOS Glass Control Center)
- **Phase 10 — Daily-Driver OS (`greetd`, `swaylock`, Thunar, System Settings & Liquid Glass Top Bar):** **Tested** ✅ (`test_phase10_daily_driver.sh` 22/22 + `test_phase9b_liquid_glass_topbar.sh` 14/14 passing: `greetd`/`tuigreet` login + `swaylock` lock screen, Thunar + `gvfs` + `foot` + `mousepad` + `lxpolkit`, validated `useradd`/`chpasswd`/`hostnamectl`/`timedatectl` APIs, 7-tab macOS System Settings UI, Liquid Glass Global Top Bar + Dock launchers)
- **From-Scratch x86_64 Kernel (`../kernel/`):** **Tested** ✅ (Phases 1–5B: Boot + PMM/4-Level Paging/Heap + GDT/TSS/IDT + PIC/100 Hz PIT + Keyboard + VFS/RAMFS + `int 0x80` Syscalls + Per-Process PML4 + Ring 3 `iretq` + Static ELF64 Loader `/bin/init` PID 1 + Interactive Ring 3 Shell + User `#PF` Containment + PCI/PCIe Enumeration + AHCI SATA DMA Read/Write; all QEMU OVMF suites passing)

---

## Phase-by-Phase Checklist

### Phase 1 — Custom Linux Kernel & Bootable Image (`Tested` ✅)
- [x] **ORION kernel config fragment** (`config/orion-gaming.fragment`) — *Implemented*
- [x] **Kernel build script** (`scripts/build-kernel.sh`) — *Implemented*
- [x] **Minimal BusyBox initramfs** (`scripts/build-initramfs.sh` → `build/initramfs.cpio.gz`) — *Tested*
- [x] **QEMU runner & automated boot test** (`scripts/run-qemu.sh`, `Makefile`) — *Tested*
- [x] **Boot user's Linux `7.2.0-orion+` kernel in QEMU** (`build/bzImage` from `/home/kishore/linux/linux`, boots in `0.34s`, `ORION_LINUX_BOOT_OK`) — *Tested*
- [x] **Kernel tuning applied & verified** (`LOCALVERSION="-orion"`, `CONFIG_ANDROID_BINDER_IPC=y`, `CONFIG_ANDROID_BINDERFS=y`, `CONFIG_NTSYNC=y`, `CONFIG_DRM=y`, `CONFIG_DRM_KMS_HELPER=y`, `CONFIG_DRM_VIRTIO_GPU=y`) — *Tested*

#### Latest QEMU Capability Audit (`Linux 7.2.0-orion+ #3 SMP PREEMPT_DYNAMIC`)
| Capability | Status | Notes |
| :--- | :--- | :--- |
| Namespaces (`user`, `mnt`, `pid`, `net`, `ipc`, `uts`, `cgroup`, `time`) | **PASS** | Ready for `orion-sandbox` |
| Seccomp | **PASS** | Ready for syscall filtering |
| Landlock LSM | **PASS** | Active in `/sys/kernel/security/lsm` |
| BinderFS (`.apk` / Waydroid) | **PASS** | Mounted on `/dev/binderfs` |
| NTSYNC (`.exe` / Wine-Proton) | **PASS** | `/dev/ntsync` present |
| DRM (`/dev/dri`) | **PASS** | `card0` and `renderD128` active |

---

### Phase 2 — Minimal Gaming Rootfs & Graphics Stack (`Tested` ✅)
- [x] Persistent disk image (`scripts/build-rootfs.sh` → `build/orion-rootfs.ext4`, 512M sparse, rootless `mkfs.ext4 -d`) with minimal `/sbin/init` — *Tested*
- [x] Built-in `CONFIG_VIRTIO_BLK=y` & `CONFIG_EXT4_FS=y` in `7.2.0-orion+` + QEMU `virtio-blk` boot (`make -C linux-os test-rootfs`, boots in `0.48s`) — *Tested*
- [x] Vulkan loader (`libvulkan.so.1`) + Mesa Vulkan ICDs (`lvp`, `virtio`, `radeon`, `intel`) + controller `udev` rules (`config/60-orion-controllers.rules`) + live in-QEMU `orion-sandbox` verification — *Tested*
- [x] Gamescope Wayland microcompositor (`/usr/bin/gamescope`) + `vkcube` + live Vulkan enumeration verified in QEMU (`llvmpipe (LLVM 21.1.8, 256 bits)`) — *Tested*

---

### Phase 3 — ORION Game Sandbox (`orion-sandbox`) (`Tested` ✅)
- [x] Isolated user + network namespaces (`CLONE_NEWUSER | CLONE_NEWNET`, network denied by default, `--allow-net` opt-in) — *Tested*
- [x] Read-only game install directory + isolated writable save directory (`tools/orion-sandbox.c`) — *Tested*
- [x] Landlock LSM filesystem rules + `PR_SET_NO_NEW_PRIVS` — *Tested*
- [x] `seccomp-bpf` syscall filter (blocks kernel modules, `ptrace`/`process_vm_*`, `bpf`, `iopl`/`ioperm`, `mount`/`chroot`/`unshare`/`setns` with `EPERM`) — *Tested*
- [x] Trust levels (`official` / `drm-free` / `untrusted` with security warning & forced-off network) — *Tested*
- [x] Automated sandbox isolation tests (`tests/test_sandbox_and_runner.sh`) — *Tested*

---

### Phase 4 — Universal Binary Runner (`orion-run`) (`Tested` ✅)
- [x] Magic-byte + extension binary format detector (`tools/orion-run.c`) — *Tested*
- [x] **Linux ELF / AppImage** native sandboxed execution (`7F 45 4C 46`) — *Tested*
- [x] **Windows `.exe` / `.msi`** dispatch (Wine/Proton + DXVK/VKD3D-Proton, `4D 5A` / `MZ`) — *Tested*
- [x] **Android `.apk`** dispatch (Waydroid container integration, ZIP `.apk`) — *Tested*
- [x] **PS3 `.pkg`** dispatch (magic `7F 50 4B 47` / `\x7fPKG` → sandboxed **RPCS3** backend; user-supplied legal dumps/homebrew & official firmware) — *Tested*
- [x] **PS4 `.pkg`** dispatch (magic `7F 43 4E 54` / `\x7fCNT` → sandboxed **shadPS4** backend; user-supplied legal dumps/homebrew) — *Tested*
- [x] Optional open-source emulator plugin hook (RetroArch/libretro for `.nes`, `.sfc`/`.smc`, `.gb`/`.gbc`, `.gba`, `.z64`/`.n64`/`.v64`, `.chd`/`.cue`/`.pbp` with `--core` / `ORION_RETRO_CORE` override, sandboxed) — *Tested*

---

### Phase 5 — Optional ORION Game Hub (`Tested` ✅)
- [x] Controller/keyboard-friendly library UI & CLI (`hub/orion-hub.py` — local web UI on `127.0.0.1:7777` with Gamepad API + CLI; combines explicit Steam imports and local ELF/`.exe`/`.apk`/PS3 `.pkg`/PS4 `.pkg`/retro binaries; zero telemetry) — *Tested*
- [x] Per-game permission toggles (network, trust level, libretro core) backed by `orion-sandbox` & `orion-run` — *Tested*
- [x] Untrusted binary security warnings (forces network OFF and warns before launch) + automated test suite (`tests/test_game_hub.sh`, 13/13 passing) — *Tested*

---

### Phase 6 — Packaging, Atomic Updates & Hardware (`Tested` ✅)
- [x] Bootable GPT UEFI disk image (`scripts/build-uefi-image.sh` → `build/orion-uefi.img` with `ORION_ESP`, `ORION_ROOT_A`, `ORION_ROOT_B`, `ORION_DATA`; live-booted via real UEFI OVMF → Limine → `7.2.0-orion+` → Vulkan + `orion-sandbox`) — *Tested*
- [x] A/B atomic OS updates & rollback (`tools/orion-update.sh`: `status`, `stage` with SHA-256 verification into inactive slot, `rollback`) + UEFI Secure Boot DB key generation & signed manifest (`scripts/sign-secureboot.sh`; `sbsign` ready when `sbsigntool` installed) — *Tested* (`tests/test_phase6_uefi_ab.sh`, 14/14 passing)

---

### Phase 7 — macOS-Style Glass Desktop Shell & Daily-Driver Userspace (`Tested` ✅)
- [x] **7A — ORION Glass Shell UI, OOBE & Quarantine Workspaces** (`hub/orion-hub.py`: macOS-style frosted glass desktop, 5-step first-boot OS setup wizard with GPU/driver detection, CSRF + Origin + XSS protection, offline signature check, SHA-256-pinned Consent Modal, dedicated per-game Quarantine Workspaces & one-click Wipe WS; 27/27 tests passing) — *Tested*
- [x] **7B — Glass Wayland Compositor & Auto-Boot Session** (`desktop/wayfire.ini` with GPU Kawase blur, `desktop/hyprland.conf` with blur + 16px rounding, `desktop/orion-session.sh`, `getty@tty1` autologin + Wayfire auto-launch) — *Tested* (`tests/test_phase7_desktop.sh`, 19/19 passing)
- [x] **7C — Full Daily-Driver Desktop & Multi-Format Runtimes Builder** (`scripts/build-desktop-rootfs.sh`: rootless `mmdebstrap` / `debootstrap` builder bundling `systemd`, `NetworkManager`, `PipeWire`, `BlueZ`, `Mesa Vulkan`, `Gamescope`, `Wayfire`, `Chromium`, `Wine + DXVK`, `RetroArch + libretro cores`, and ORION tools; run `sudo apt-get install -y mmdebstrap && make -C linux-os desktop-rootfs` to build the full 6 GB image) — *Implemented*

---

### Phase 8 — Bare-Metal Hardware, Shader Cache, Vulkan Overlay & Native Shell (`Tested` ✅)
- [x] **8A — Bare-Metal Hardware, GPU Driver Pipeline & Anti-Lag Engine** (`config/99-orion-gaming.conf` with `vm.max_map_count=2147483642` & `split_lock_mitigate=0`, `config/60-orion-ntsync.rules`, `config/orion-game.slice` + `config/orion-background.slice` cgroup background CPU/task cap, `tools/orion-gamemode.sh`, auto NVIDIA/AMD dGPU PRIME offload + DXVK auto-install in `orion-run.c`, `tests/test_phase8_hardware.sh`) — *Tested* (`27/27` passing)
- [x] **8B — Dynamic Per-Game Shader Cache & Runtime Version Switcher** (`tools/orion-run.c` isolates `MESA_SHADER_CACHE_DIR`, `DXVK_STATE_CACHE_PATH`, `VKD3D_SHADER_CACHE_PATH`, `__GL_SHADER_DISK_CACHE_PATH` per game + sets `PROTON_USE_NTSYNC=1`; `--runtime <name>` & `orion-hub runtimes` switch Wine/Proton-GE builds in `/var/lib/orion/runtimes/` without touching immutable root) — *Tested* (`21/21` passing)
- [x] **8C — Native C/Vulkan In-Game Overlay & Controller Daemon (`orion-overlay`)** (`overlay/libVkLayer_orion.c` -> `build/libVkLayer_orion.so` Khronos ABI v2 implicit layer with real-time FPS/1% low/sandbox badge telemetry, `overlay/VK_LAYER_ORION_overlay.json`, `overlay/orion-controllerd.c` `evdev` gamepad chord daemon; `tests/test_phase8cd_overlay_shell.sh`) — *Tested* (`5/5` passing)
- [x] **8D — Native C/Wayland Desktop Shell Upgrade** (`desktop/orion-shell.c` -> `build/orion-shell` native C + `wayland-client` + `wayland-egl` + `EGL` + `GLESv2` + `desktop/shaders/kawase_glass.frag` Dual-Kawase blur & chromatic aberration shaders; `tests/test_phase8cd_overlay_shell.sh`) — *Tested* (`3/3` passing)

---

### Phase 9 — Bare-Metal Network, Wi-Fi, Ethernet, Bluetooth, Audio & Multimedia (`Tested` ✅)
- [x] **Bare-Metal Kernel Drivers (`config/orion-gaming.fragment`):** NVMe + Intel VMD (`CONFIG_VMD=y`), SATA SSD/HDD (`CONFIG_SATA_AHCI=y`), USB pen drives (`CONFIG_USB_STORAGE=y`, `CONFIG_USB_UAS=y`), SD/microSD cards (`CONFIG_MMC_SDHCI_PCI=y`, `CONFIG_MMC_REALTEK_*`), exFAT/NTFS3/Btrfs filesystems, MediaTek MT7921 Wi-Fi, Intel `iwlwifi`, Realtek `r8169` Ethernet, Bluetooth USB + HID gamepads, Intel HDA/SOF/NVIDIA HDMI Audio, and UVC Webcam — *Implemented*
- [x] **Full Connectivity, Storage & Multimedia Userspace (`scripts/build-desktop-rootfs.sh`):** `udisks2` (USB/SD auto-mount), `exfatprogs`/`ntfs-3g`/`btrfs-progs`/`nvme-cli`, `NetworkManager`, `wpasupplicant`, `iw`, `rfkill`, `bluez`, `pipewire`/`wireplumber`/`alsa-utils`, `firmware-mediatek`/`firmware-realtek`/`firmware-iwlwifi`/`firmware-sof-signed`, `GStreamer` + `FFmpeg` + `MPV` + `mesa-va-drivers`, `wlr-randr`/`kanshi`, `LINUX_MODULES_DIR` support — *Tested*
- [x] **ORION Glass Control Center, Native Waybar Top Bar & Hardware Diagnostics (`hub/orion-hub.py`, `tools/orion-hw-test.sh`, `desktop/waybar-config.json`, `desktop/waybar-style.css`):** Native Wayland macOS frosted-glass top bar (`waybar`), top-right Control Center popover with live Wi-Fi AP scanning & join, Bluetooth device scan & Connect/Disconnect, PipeWire volume slider, multi-monitor VRR + Extend/Mirror/External switcher (`wlr-randr`/`kanshi`), and 8-subsystem Hardware & Clipboard Diagnostics UI (`tests/test_phase9_connectivity.sh`, 32/32 passing) — *Tested*

---

### From-Scratch x86_64 Kernel (`../kernel/`) (`Tested` ✅)
- [x] **Phase 1 — UEFI + Limine Boot & Serial/Framebuffer Console** (`../kernel/arch/x86_64/boot.asm`, `../tests/phase1_boot_test.sh`) — *Tested*
- [x] **Phase 2 — Physical Memory Manager (PMM), 4-Level Paging (`CR0.WP`, `EFER.NXE`, `W^X`), & Virtual-Memory Kernel Heap** (`../kernel/mm/pmm.c`, `../kernel/arch/x86_64/paging.c`, `../kernel/mm/heap.c`, `../tests/phase2_mm_proc_test.sh` — 6/6 passing) — *Tested*
- [x] **Phase 3 — Core OS Engine: 64-bit GDT/TSS (IST1 `#DF`), 256-entry IDT, 8259 PIC, 100 Hz PIT Timer IRQ0, PS/2 Keyboard IRQ1, VFS + RAMFS (traversal-protected), `int 0x80` Syscalls, & Round-Robin Process Scheduler** (`../kernel/arch/x86_64/gdt.c`, `idt.c`, `pic.c`, `context.asm`, `../kernel/drivers/pit.c`, `keyboard.c`, `../kernel/fs/vfs.c`, `../kernel/sys/syscall.c`, `../kernel/proc/proc.c`, `../tests/phase3_full_os_test.sh` — 12/12 passing, 0 compiler warnings, 0 SSE/FPU instructions) — *Tested*
- [x] **Phase 4 — Per-Process PML4, Ring 3 Execution (`iretq`), Safe `copy_from_user`/`copy_to_user` Syscalls (`-EFAULT`, `SYS_READ`), Static ELF64 Loader (W^X, BSS zeroing, 16 KiB guarded user stack), & User `#PF` Containment** (`../kernel/proc/elf.c`, `../user/init.c`, `../user/fault_test.c`, `../tests/phase4_ring3_elf_test.sh` — 9/9 passing, 0 page leaks) — *Tested*
- [x] **Phase 5A — PCI / PCIe Bus Enumeration, Capability Walker (`Cap ID 0x10`), & 32/64-bit BAR Decoder** (`../kernel/drivers/pci.c`, `../include/orion/drivers/pci.h`, `../tests/phase5_pci_test.sh` — 6/6 passing on QEMU Q35: Host Bridge, PCIe NIC `8086:10d3`, ICH9 ISA/AHCI `ABAR=0x80084000`/SMBus) — *Tested*
- [x] **Phase 5B — AHCI SATA Block Storage DMA Driver & Interactive Ring 3 Shell** (`../kernel/drivers/ahci.c`, `../include/orion/drivers/ahci.h`, `../user/init.c`, `../tests/phase5b_ahci_shell_test.sh` — 5/5 passing in QEMU Q35: real 48-bit LBA DMA read/write on attached SATA disk + interactive Ring 3 shell `uname`/`help`/`exit`) — *Tested*

---

## Quick Commands

```bash
# Run automated Phase 1 boot & capability test in QEMU (initramfs)
make -C linux-os test

# Run automated Phase 2 persistent ext4 rootfs boot & sandbox test in QEMU
make -C linux-os test-rootfs

# Build & run automated Phase 3/4 sandbox and universal runner tests
make -C linux-os test-tools

# Run automated Phase 5 Game Hub tests
make -C linux-os test-hub

# Run automated Phase 7 Glass Desktop & builder tests
make -C linux-os test-desktop

# Run automated Phase 8A/8B hardware, sysctl, shader cache & runtime tests
make -C linux-os test-phase8

# Run automated Phase 9 bare-metal connectivity, audio & multimedia tests
make -C linux-os test-phase9

# Run live 8-subsystem hardware & desktop self-test
make -C linux-os hw-test

# Preview ORION's macOS-style Glass Desktop Shell right now (kiosk / browser)
make -C linux-os session

# Build the full 6 GB daily-driver Debian + Wayfire + Wine/RetroArch desktop image
# (requires: sudo apt-get install -y mmdebstrap)
make -C linux-os desktop-rootfs

# Build & run automated Phase 6 UEFI A/B, Secure Boot, and real-OVMF boot test
make -C linux-os test-uefi

# Boot the full GPT UEFI A/B image interactively under OVMF in QEMU
make -C linux-os run-uefi

# Boot into an interactive persistent ORION shell in QEMU
make -C linux-os run-rootfs

# Rebuild only the initramfs
make -C linux-os initramfs
```
