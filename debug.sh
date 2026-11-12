#!/usr/bin/env bash
#
# debug.sh — Boot ORION in QEMU with GDB attached
#
# QEMU waits for GDB to connect (-S flag). GDB connects to port 1234.
#
# Usage:
#   ./debug.sh        # QEMU starts and waits for GDB
#   # In another terminal:
#   x86_64-elf-gdb iso/boot/kernel.elf -ex "target remote :1234"
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

OVMF="/usr/share/ovmf/OVMF.fd"
ISO="iso/orion.iso"
GDB_PORT="1234"
KERNEL_ELF="iso/boot/kernel.elf"

if [ ! -f "$OVMF" ]; then
    echo "ERROR: OVMF firmware not found at $OVMF"
    echo "Install: sudo apt install ovmf"
    exit 1
fi

if [ ! -f "$ISO" ]; then
    echo "ISO not found. Building..."
    make iso
fi

echo "=== ORION — QEMU + GDB ==="
echo "ISO: $ISO"
echo "GDB port: $GDB_PORT"
echo "Kernel ELF: $KERNEL_ELF"
echo
echo "In another terminal, run:"
echo "  $HOME/orion-tools/x86_64-elf/bin/x86_64-elf-gdb $KERNEL_ELF \\"
echo "    -ex \"target remote :$GDB_PORT\""
echo
echo "QEMU is waiting for GDB connection..."
echo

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
    -s -S \
    "$@"
