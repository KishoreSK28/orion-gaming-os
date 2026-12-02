#!/usr/bin/env bash
# ORION Phase 5B Automated QEMU Test Suite:
# AHCI SATA Block Storage DMA Read/Write + Interactive Ring 3 Shell
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ISO="$ROOT_DIR/iso/orion.iso"
OVMF="${OVMF_PATH:-/usr/share/ovmf/OVMF.fd}"
SERIAL_LOG="$(mktemp /tmp/orion-phase5b-serial.XXXXXX.log)"
DISK_IMG="$(mktemp /tmp/orion-ahci-disk.XXXXXX.img)"
trap 'rm -f "$SERIAL_LOG" "$DISK_IMG"' EXIT

# Create a 1 MiB raw SATA disk image with signature at LBA 0
dd if=/dev/zero of="$DISK_IMG" bs=1024 count=1024 status=none
printf 'ORION_AHCI_DISK_OK' | dd of="$DISK_IMG" bs=1 conv=notrunc status=none

echo "=== Booting ORION Phase 5B (AHCI DMA + Ring 3 Shell) in QEMU Q35 ==="
timeout 25 qemu-system-x86_64 \
    -machine q35 \
    -m 2G \
    -bios "$OVMF" \
    -cdrom "$ISO" \
    -boot once=d \
    -drive file="$DISK_IMG",if=none,id=sata0,format=raw \
    -device ide-hd,drive=sata0,bus=ide.0 \
    -chardev file,id=charserial,path="$SERIAL_LOG" \
    -serial chardev:charserial \
    -display none \
    -vga none \
    -no-reboot || true

echo "=== Captured Serial Output ==="
cat "$SERIAL_LOG"
echo "=============================="

PASS=0
FAIL=0
check_marker() {
    local marker="$1"
    if grep -qF "$marker" "$SERIAL_LOG"; then
        echo "[PASS] $marker"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] Missing marker: $marker"
        FAIL=$((FAIL + 1))
    fi
}

check_marker "sh> ORION OS x86_64 (Ring 3 Shell)"
check_marker "RING3_SHELL: PASS"
check_marker "PCI_ENUM: PASS"
check_marker "AHCI_BLK: PASS"
check_marker "ORION_FULL_OS_CORE_OK"

if grep -qF "FAIL" "$SERIAL_LOG" || grep -qF "[PANIC]" "$SERIAL_LOG"; then
    echo "[FAIL] Kernel or Ring 3 shell reported FAIL or PANIC!"
    FAIL=$((FAIL + 1))
fi

echo "=== Phase 5B AHCI + Ring 3 Shell Test Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
