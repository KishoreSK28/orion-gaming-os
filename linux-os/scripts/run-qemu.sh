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

APPEND="console=ttyS0 quiet"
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
