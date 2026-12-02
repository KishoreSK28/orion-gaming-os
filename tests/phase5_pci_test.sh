#!/usr/bin/env bash
# ORION Phase 5 Automated QEMU Test Suite: PCI / PCIe Bus Enumeration
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ISO="$ROOT_DIR/iso/orion.iso"
OVMF="${OVMF_PATH:-/usr/share/ovmf/OVMF.fd}"
SERIAL_LOG="$(mktemp /tmp/orion-phase5-pci.XXXXXX.log)"
trap 'rm -f "$SERIAL_LOG"' EXIT

if [ ! -f "$ISO" ]; then
    echo "FAIL: ISO not found at $ISO"
    exit 1
fi
if [ ! -f "$OVMF" ]; then
    echo "FAIL: OVMF firmware not found at $OVMF"
    exit 1
fi

echo "=== Booting ORION Phase 5 (PCI/PCIe Enumeration) in QEMU Q35 (UEFI/OVMF) ==="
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

check_marker "=== PCI / PCIe Device Enumeration ==="
check_marker "(Host Bridge)"
check_marker "(SATA/AHCI Controller)"
check_marker "ahci_abar="
check_marker "PCI_ENUM: PASS"
check_marker "ORION_PHASE5_PCI_OK"

if grep -qF "FAIL" "$SERIAL_LOG" || grep -qF "[PANIC]" "$SERIAL_LOG"; then
    echo "[FAIL] Kernel reported FAIL or PANIC!"
    FAIL=$((FAIL + 1))
fi

echo "=== Phase 5 PCI/PCIe Test Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
