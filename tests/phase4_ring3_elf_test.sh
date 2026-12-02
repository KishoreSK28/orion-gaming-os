#!/usr/bin/env bash
# ORION Phase 4 Automated QEMU Test Suite:
# Per-Process PML4 + Ring 3 (iretq) + Safe Syscalls (-EFAULT / SYS_READ) +
# Static ELF64 Loader (/bin/init PID 1) + User #PF Fault Containment
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ISO="$ROOT_DIR/iso/orion.iso"
OVMF="${OVMF_PATH:-/usr/share/ovmf/OVMF.fd}"
SERIAL_LOG="$(mktemp /tmp/orion-phase4-serial.XXXXXX.log)"
trap 'rm -f "$SERIAL_LOG"' EXIT

if [ ! -f "$ISO" ]; then
    echo "FAIL: ISO not found at $ISO"
    exit 1
fi
if [ ! -f "$OVMF" ]; then
    echo "FAIL: OVMF firmware not found at $OVMF"
    exit 1
fi

echo "=== Booting ORION Phase 4 (Ring 3 + ELF64) in QEMU (UEFI/OVMF) ==="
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
check_marker "RING3: /bin/init running as PID 1"
check_marker "RING3_EFAULT: PASS"
check_marker "RING3_READ: PASS"
check_marker "RING3_INIT: PASS"
check_marker "[USER FAULT] pid=2 vec=14"
check_marker "USER_FAULT_ISOLATED: PASS"
check_marker "ORION_PHASE4_RING3_ELF_OK"
check_marker "ORION_FULL_OS_CORE_OK"

if grep -qF "FAIL" "$SERIAL_LOG" || grep -qF "[PANIC]" "$SERIAL_LOG"; then
    echo "[FAIL] Kernel or user test reported FAIL or PANIC!"
    FAIL=$((FAIL + 1))
fi

echo "=== Phase 4 Ring 3 & ELF64 Test Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
