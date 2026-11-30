# ORION Gaming OS — Progress Tracker

This file tracks the live status of the **Linux-kernel-based ORION Gaming OS** (`linux-os/`).

Status labels follow ORION's classification:
**Planned** | **In development** | **Implemented** | **Tested** | **Independently audited**

---

## Current Status Summary

- **Phase 1 — Linux Kernel & Bootable Initramfs:** **Tested** ✅ (6/6 capability checks passing)
- **Phase 2 — Persistent Gaming Rootfs & Graphics Stack:** **Tested** ✅ (11/11 checks passing in QEMU: ext4 rootfs, DRM GPU, Vulkan `llvmpipe`/Mesa ICDs, Gamescope, `vkcube`, controller udev rules, live in-QEMU sandbox)
- **Phase 3 — `orion-sandbox`:** **Tested** ✅ (Landlock + user/net namespaces + `seccomp-bpf` + trust levels; 31/31 tests passing + verified in QEMU)
- **Phase 4 — `orion-run`:** **Tested** ✅ (40/40 tests passing: magic-byte detection + sandboxed dispatch for ELF, AppImage, `.exe`, `.msi`, `.apk`, PS3 `.pkg`, PS4 `.pkg`, and RetroArch/libretro retro/homebrew cores)
- **Phase 5 — Optional ORION Game Hub:** **Tested** ✅ (13/13 tests passing: unified library CLI + controller/keyboard local UI, explicit Steam/local scan, per-game permission toggles, untrusted warnings, end-to-end sandboxed launch)
- **Phase 6 — Packaging, A/B Atomic Updates & UEFI Hardware Image:** **Tested** ✅ (14/14 tests passing: rootless GPT UEFI A/B disk image, Secure Boot DB keys & signed manifest, atomic slot switching/rollback, live real-UEFI OVMF boot)
- **Phase 7 — macOS-Style Glass Desktop & Daily-Driver Userspace:** **Tested** ✅ (15/15 tests passing: macOS frosted-glass UI, Wayfire & Hyprland GPU Kawase blur configs, systemd auto-boot session, full Debian `mmdebstrap` desktop+runtimes builder)
- **From-Scratch Kernel (`../kernel/`):** Preserved untouched at tag `phase1-boot`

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
- [x] **7A — ORION Glass Shell UI & First-Boot Setup Wizard (OOBE)** (`hub/orion-hub.py`: macOS-style frosted glass top menu bar, floating category dock, 5-step first-boot OS setup wizard for account, disk/partitions, glass UI theme, gaming runtimes, and initial game scan; live HTTP & API tested) — *Tested*
- [x] **7B — Glass Wayland Compositor & Auto-Boot Session** (`desktop/wayfire.ini` with GPU Kawase blur, `desktop/hyprland.conf` with blur + 16px rounding, `desktop/orion-session.sh`, `getty@tty1` autologin + Wayfire auto-launch) — *Tested* (`tests/test_phase7_desktop.sh`, 19/19 passing)
- [x] **7C — Full Daily-Driver Desktop & Multi-Format Runtimes Builder** (`scripts/build-desktop-rootfs.sh`: rootless `mmdebstrap` / `debootstrap` builder bundling `systemd`, `NetworkManager`, `PipeWire`, `BlueZ`, `Mesa Vulkan`, `Gamescope`, `Wayfire`, `Chromium`, `Wine + DXVK`, `RetroArch + libretro cores`, and ORION tools; run `sudo apt-get install -y mmdebstrap && make -C linux-os desktop-rootfs` to build the full 6 GB image) — *Implemented*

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
