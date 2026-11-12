#!/usr/bin/env bash
#
# tests/phase1_boot_test.sh — Automated Phase 1 boot test
#
# Boots ORION in QEMU with OVMF and verifies serial output contains
# "ORION kernel loaded".
#
# Exit codes:
#   0 — Test passed (expected serial output found)
#   1 — Test failed (QEMU error, timeout, or missing output)
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ORION_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$ORION_DIR"

ISO="iso/orion.iso"
OVMF="/usr/share/ovmf/OVMF.fd"
SERIAL_LOG="/tmp/orion_serial_phase1.log"
TIMEOUT_SECONDS=30

echo "=== ORION Phase 1 Boot Test ==="

# Ensure ISO exists
if [ ! -f "$ISO" ]; then
    echo "ISO not found. Building..."
    make iso
fi

if [ ! -f "$OVMF" ]; then
    echo "ERROR: OVMF firmware not found at $OVMF"
    echo "Install: apt install ovmf"
    exit 1
fi

echo "ISO: $ISO"
echo "OVMF: $OVMF"
echo "Serial log: $SERIAL_LOG"
echo "Timeout: ${TIMEOUT_SECONDS}s"
echo

# Run QEMU with serial to a file (pipe serial output through tee)
# We use -chardev file to capture serial output directly
rm -f "$SERIAL_LOG"

qemu-system-x86_64 \
    -machine q35 \
    -cpu host \
    -m 2G \
    -bios "$OVMF" \
    -cdrom "$ISO" \
    -boot once=d \
    -chardev file,id=charserial,path="$SERIAL_LOG" \
    -serial chardev:charserial \
    -display none \
    -vga none \
    -no-reboot \
    -serial none \
    -parallel none \
    &
    QEMU_PID=$!

# Wait for QEMU to produce output or timeout
ELAPSED=0
while [ $ELAPSED -lt $TIMEOUT_SECONDS ]; do
    if [ -f "$SERIAL_LOG" ] && grep -q "ORION kernel loaded" "$SERIAL_LOG" 2>/dev/null; then
        echo "PASS: 'ORION kernel loaded' found in serial output"
        echo "--- Serial output ---"
        cat "$SERIAL_LOG"
        echo "---------------------"
        kill $QEMU_PID 2>/dev/null || true
        wait $QEMU_PID 2>/dev/null || true
        exit 0
    fi

    # Check if QEMU exited
    if ! kill -0 $QEMU_PID 2>/dev/null; then
        wait $QEMU_PID 2>/dev/null
        echo "FAIL: QEMU exited before expected output"
        echo "--- Serial output ---"
        cat "$SERIAL_LOG" 2>/dev/null || echo "(no output)"
        echo "---------------------"
        exit 1
    fi

    sleep 1
    ELAPSED=$((ELAPSED + 1))
done

echo "FAIL: Timeout after ${TIMEOUT_SECONDS}s waiting for serial output"
echo "--- Serial output ---"
cat "$SERIAL_LOG" 2>/dev/null || echo "(no output)"
echo "---------------------"
kill $QEMU_PID 2>/dev/null || true
wait $QEMU_PID 2>/dev/null || true
exit 1
