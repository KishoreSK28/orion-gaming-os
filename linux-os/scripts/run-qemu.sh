#!/usr/bin/env bash
#
# run-qemu.sh — Boot ORION Linux Gaming OS in QEMU (no host disk changes)
#
# Modes:
#   BOOT_MODE=initramfs (default) — fast BusyBox initramfs boot
#   BOOT_MODE=rootfs              — persistent ext4 disk image via virtio-blk
#
# Usage:
#   ./linux-os/scripts/run-qemu.sh
#   BOOT_MODE=rootfs ./linux-os/scripts/run-qemu.sh
#   ORION_TEST=1 BOOT_MODE=rootfs ./linux-os/scripts/run-qemu.sh
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"

BOOT_MODE="${BOOT_MODE:-initramfs}"
KERNEL_IMAGE="${KERNEL_IMAGE:-$BUILD_DIR/bzImage}"
INITRAMFS="${INITRAMFS:-$BUILD_DIR/initramfs.cpio.gz}"
ROOTFS_IMG="${ROOTFS_IMG:-$BUILD_DIR/orion-rootfs.ext4}"
ORION_TEST="${ORION_TEST:-0}"

if [ ! -f "$KERNEL_IMAGE" ]; then
    echo "ERROR: Kernel image not found at: $KERNEL_IMAGE"
    echo "Build it first or pass KERNEL_IMAGE=/path/to/bzImage"
    exit 1
fi

APPEND="console=ttyS0 tsc=reliable quiet"
QEMU_DISPLAY=(-nographic)
STORAGE_ARGS=()

if [ "$BOOT_MODE" = "rootfs" ]; then
    if [ ! -f "$ROOTFS_IMG" ]; then
        echo "Rootfs image not found; building..."
        "$SCRIPT_DIR/build-rootfs.sh"
    fi
    APPEND="$APPEND root=/dev/vda rw rootwait init=/sbin/init"
    STORAGE_ARGS=(-drive "file=$ROOTFS_IMG,format=raw,if=virtio")
else
    if [ ! -f "$INITRAMFS" ]; then
        echo "Initramfs not found; building..."
        "$SCRIPT_DIR/build-initramfs.sh"
    fi
    STORAGE_ARGS=(-initrd "$INITRAMFS")
fi

if [ "$ORION_TEST" = "1" ]; then
    APPEND="$APPEND orion.test=1"
fi

KVM_ARGS=()
if [ -w /dev/kvm ]; then
    KVM_ARGS=(-enable-kvm -cpu host)
else
    KVM_ARGS=(-cpu max)
fi

if [ "$BOOT_MODE" = "desktop-vm" ]; then
    UEFI_IMG="${UEFI_IMG:-$BUILD_DIR/orion-desktop-uefi.img}"
    OVMF="${OVMF_PATH:-/usr/share/ovmf/OVMF.fd}"
    if [ ! -f "$UEFI_IMG" ]; then
        echo "ERROR: Desktop UEFI image not found at $UEFI_IMG"
        echo "Build it first with: make -C linux-os uefi-desktop-image"
        exit 1
    fi

    # Prefer virtio-vga-gl + GTK GL for real VirGL 3D acceleration; fall back to -vga virtio
    GPU_ARGS=(-vga virtio -display sdl)
    if qemu-system-x86_64 -display help 2>/dev/null | grep -qw "gtk" && \
       [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        GPU_ARGS=(-device virtio-vga-gl -display gtk,gl=on)
    elif qemu-system-x86_64 -display help 2>/dev/null | grep -qw "sdl" && \
         [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        GPU_ARGS=(-device virtio-vga-gl -display sdl,gl=on)
    fi

    echo "=== Booting ORION Desktop VM (UEFI + VirGL/Wayfire) ==="
    echo "Image:   $UEFI_IMG"
    echo "Display: ${GPU_ARGS[*]}"
    exec qemu-system-x86_64 \
        -machine q35 \
        "${KVM_ARGS[@]}" \
        -m 4G \
        -smp 4 \
        -bios "$OVMF" \
        -drive "file=$UEFI_IMG,format=raw,if=virtio" \
        "${GPU_ARGS[@]}" \
        -device qemu-xhci \
        -device usb-tablet \
        -device usb-kbd \
        -device virtio-keyboard-pci \
        -device virtio-mouse-pci \
        -netdev user,id=net0 \
        -device virtio-net-pci,netdev=net0 \
        -audiodev pa,id=snd0 \
        -device ich9-intel-hda \
        -device hda-duplex,audiodev=snd0 \
        -serial stdio \
        -no-reboot \
        "$@"
fi

echo "=== Booting ORION Linux Gaming OS in QEMU ($BOOT_MODE) ==="
echo "Kernel: $KERNEL_IMAGE"
if [ "$BOOT_MODE" = "rootfs" ]; then
    echo "Rootfs: $ROOTFS_IMG"
else
    echo "Initrd: $INITRAMFS"
fi
echo

exec qemu-system-x86_64 \
    -machine q35 \
    "${KVM_ARGS[@]}" \
    -m 2G \
    -smp 2 \
    -kernel "$KERNEL_IMAGE" \
    "${STORAGE_ARGS[@]}" \
    -append "$APPEND" \
    -device virtio-gpu-pci \
    "${QEMU_DISPLAY[@]}" \
    -no-reboot \
    "$@"
