#!/usr/bin/env bash
# ORION Full Core OS Kernel QEMU OVMF Automated Test Suite
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ISO="$ROOT_DIR/iso/orion.iso"
OVMF="${OVMF_PATH:-/usr/share/ovmf/OVMF.fd}"
SERIAL_LOG="$(mktemp /tmp/orion-full-os-serial.XXXXXX.log)"
trap 'rm -f "$SERIAL_LOG"' EXIT

if [ ! -f "$ISO" ]; then
    echo "FAIL: ISO not found at $ISO"
    exit 1
fi
if [ ! -f "$OVMF" ]; then
    echo "FAIL: OVMF firmware not found at $OVMF"
    exit 1
fi

echo "=== Booting ORION Full Core OS ISO in QEMU (UEFI/OVMF) ==="
timeout 25 qemu-system-x86_64 \
    -machine q35 \
    -m 2G \
    -bios "$OVMF" \
    -cdrom "$ISO" \
    -boot once=d \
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

check_marker "ORION kernel loaded"
check_marker "GDT_IDT: PASS"
check_marker "PMM: PASS"
check_marker "PAGING: PASS"
check_marker "HEAP: PASS"
check_marker "TIMER_IRQ: PASS"
check_marker "KEYBOARD: PASS"
check_marker "VFS_RAMFS: PASS"
check_marker "syscall: int 0x80 write ok"
check_marker "SYSCALL: PASS"
check_marker "PROC: PASS"
check_marker "ORION_FULL_OS_CORE_OK"

if grep -qF "FAIL" "$SERIAL_LOG" || grep -qF "[PANIC]" "$SERIAL_LOG"; then
    echo "[FAIL] Kernel reported FAIL or PANIC in serial output!"
    FAIL=$((FAIL + 1))
fi

echo "=== Full Core OS Test Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
