#!/usr/bin/env bash
#
# run.sh — Boot ORION in QEMU with UEFI/OVMF
#
# Uses a virtual disk/ISO only. Never touches host bootloader or partitions.
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

OVMF="/usr/share/ovmf/OVMF.fd"
ISO="iso/orion.iso"

if [ ! -f "$OVMF" ]; then
    echo "ERROR: OVMF firmware not found at $OVMF"
    echo "Install: sudo apt install ovmf"
    exit 1
fi

if [ ! -f "$ISO" ]; then
    echo "ISO not found at $ISO. Building..."
    make iso
fi

echo "=== ORION — Booting in QEMU (UEFI/OVMF) ==="
echo "ISO: $ISO"
echo "OVMF: $OVMF"
echo "Serial output is on TCP port 4444 (use: nc -l 4444)"
echo "Press Ctrl+C to stop QEMU"
echo

# QEMU x86_64, UEFI via OVMF, boot from ISO
# Serial: stdio (use -serial stdio) or TCP
# For reliable serial capture, we use -chardev socket + -serial chardev
qemu-system-x86_64 \
    -machine q35 \
    -cpu host \
    -m 2G \
    -bios "$OVMF" \
    -cdrom "$ISO" \
    -boot once=d \
    -serial stdio \
    -vga std \
    -display sdl,gl=on \
    -no-reboot \
    "$@"
