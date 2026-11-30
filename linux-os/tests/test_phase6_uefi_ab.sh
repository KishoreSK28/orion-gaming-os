#!/usr/bin/env bash
#
# test_phase6_uefi_ab.sh — Verify Phase 6 UEFI A/B image, Secure Boot signing,
#                          atomic slot switching/rollback, and real OVMF boot.
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
OVMF="/usr/share/ovmf/OVMF.fd"

PASS=0
FAIL=0

assert_contains() {
    local name="$1" hay="$2" needle="$3"
    if echo "$hay" | grep -qF -- "$needle"; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (missing '$needle')"
        FAIL=$((FAIL + 1))
    fi
}

echo "=== Phase 6 — UEFI A/B Packaging, Signing & OVMF Boot Test ==="

# 1. Build UEFI A/B image (with orion.test=1 for automated shutdown)
ORION_TEST=1 "$OS_DIR/scripts/build-uefi-image.sh"

# 2. Generate Secure Boot DB keys & sign SHA256SUMS manifest
sign_out="$("$OS_DIR/scripts/sign-secureboot.sh")"
assert_contains "Secure Boot DB key & manifest signature verified" "$sign_out" "signed & verified"

# 3. Verify GPT A/B partition layout
gpt_out="$(sgdisk -p "$BUILD_DIR/orion-uefi.img")"
assert_contains "GPT has ORION_ESP"    "$gpt_out" "ORION_ESP"
assert_contains "GPT has ORION_ROOT_A" "$gpt_out" "ORION_ROOT_A"
assert_contains "GPT has ORION_ROOT_B" "$gpt_out" "ORION_ROOT_B"
assert_contains "GPT has ORION_DATA"   "$gpt_out" "ORION_DATA"

# 4. Verify A/B atomic update staging & rollback
st1="$("$OS_DIR/tools/orion-update.sh" status "$BUILD_DIR/orion-uefi.img")"
assert_contains "Initial active slot is A" "$st1" "active_slot=A"

st2="$("$OS_DIR/tools/orion-update.sh" stage "$BUILD_DIR/orion-uefi.img" "$BUILD_DIR/bzImage" "$BUILD_DIR/orion-rootfs.ext4" "$BUILD_DIR/SHA256SUMS")"
assert_contains "SHA-256 verification passed during staging" "$st2" "SHA-256 checksum verification PASSED"
assert_contains "Atomic switch activated Slot B" "$st2" "active_slot=B"

st3="$("$OS_DIR/tools/orion-update.sh" status "$BUILD_DIR/orion-uefi.img")"
assert_contains "Status confirms active slot is B" "$st3" "active_slot=B"

st4="$("$OS_DIR/tools/orion-update.sh" rollback "$BUILD_DIR/orion-uefi.img")"
assert_contains "Rollback restored Slot A" "$st4" "active_slot=A"

# 5. Boot real UEFI firmware (OVMF) -> Limine -> Linux 7.2.0-orion+ -> GPT ORION_ROOT_A!
echo "=== Booting orion-uefi.img via real UEFI (OVMF) in QEMU ==="
KVM_ARGS=()
if [ -w /dev/kvm ]; then
    KVM_ARGS=(-enable-kvm -cpu host)
else
    KVM_ARGS=(-cpu max)
fi

boot_log="$BUILD_DIR/uefi-boot-test.log"
rm -f "$boot_log"
timeout 45 qemu-system-x86_64 \
    -machine q35 \
    "${KVM_ARGS[@]}" \
    -m 2G \
    -smp 2 \
    -bios "$OVMF" \
    -drive "file=$BUILD_DIR/orion-uefi.img,format=raw,if=virtio" \
    -device virtio-gpu-pci \
    -chardev "file,id=charserial,path=$boot_log" \
    -serial chardev:charserial \
    -display none \
    -no-reboot || true

boot_txt="$(tr -d '\r' < "$boot_log")"
assert_contains "UEFI OVMF booted ORION persistent rootfs" "$boot_txt" "ORION_ROOTFS_BOOT_OK"
assert_contains "UEFI boot verified DRM GPU" "$boot_txt" "[PASS] DRM GPU:"
assert_contains "UEFI boot verified Vulkan runtime" "$boot_txt" "[PASS] Vulkan runtime active"
assert_contains "UEFI boot verified live in-QEMU orion-sandbox" "$boot_txt" "[PASS] Live in-QEMU orion-sandbox"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
