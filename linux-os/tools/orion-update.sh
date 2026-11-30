#!/usr/bin/env bash
#
# orion-update.sh — A/B Atomic OS Updater & Rollback for ORION UEFI Images
#
# Usage:
#   orion-update.sh status <orion-uefi.img>
#   orion-update.sh stage  <orion-uefi.img> <new-bzImage> <new-rootfs.ext4> [sha256-file]
#   orion-update.sh rollback <orion-uefi.img>
#

set -euo pipefail

CMD="${1:-}"
IMG="${2:-}"

if [ -z "$CMD" ] || [ -z "$IMG" ] || [ ! -f "$IMG" ]; then
    echo "Usage:"
    echo "  $0 status <orion-uefi.img>"
    echo "  $0 stage  <orion-uefi.img> <bzImage> <rootfs.ext4> [sha256-file]"
    echo "  $0 rollback <orion-uefi.img>"
    exit 2
fi

P1_OFFSET=$((2048 * 512))
P2_START=133120             # 65 MiB (Slot A)
P3_START=$((133120 + 512 * 2048))  # 577 MiB (Slot B)
ESP_SPEC="${IMG}@@${P1_OFFSET}"

get_active_slot() {
    local conf
    conf="$(mtype -i "$ESP_SPEC" ::/boot/limine/limine.conf 2>/dev/null || true)"
    if echo "$conf" | grep -q '^default_entry: 2'; then
        echo "B"
    else
        echo "A"
    fi
}

flip_slot() {
    local target="$1"
    local entry=1
    [ "$target" = "B" ] && entry=2
    local tmp
    tmp="$(mktemp)"
    mtype -i "$ESP_SPEC" ::/boot/limine/limine.conf > "$tmp"
    sed -i "s/^default_entry: .*/default_entry: $entry/" "$tmp"
    mcopy -o -i "$ESP_SPEC" "$tmp" ::/boot/limine/limine.conf
    rm -f "$tmp"
}

case "$CMD" in
    status)
        ACTIVE="$(get_active_slot)"
        INACTIVE="B"; [ "$ACTIVE" = "B" ] && INACTIVE="A"
        echo "active_slot=$ACTIVE inactive_slot=$INACTIVE"
        ;;
    stage)
        NEW_KERNEL="${3:-}"
        NEW_ROOTFS="${4:-}"
        SHA_FILE="${5:-}"
        if [ ! -f "$NEW_KERNEL" ] || [ ! -f "$NEW_ROOTFS" ]; then
            echo "ERROR: Missing kernel or rootfs file for staging."
            exit 1
        fi
        if [ -n "$SHA_FILE" ] && [ -f "$SHA_FILE" ]; then
            (cd "$(dirname "$SHA_FILE")" && sha256sum -c "$(basename "$SHA_FILE")" >/dev/null)
            echo "[orion-update] SHA-256 checksum verification PASSED"
        fi

        ACTIVE="$(get_active_slot)"
        if [ "$ACTIVE" = "A" ]; then
            TARGET="B"
            TARGET_SEEK="$P3_START"
            TARGET_K="/boot/vmlinuz-b"
        else
            TARGET="A"
            TARGET_SEEK="$P2_START"
            TARGET_K="/boot/vmlinuz-a"
        fi

        echo "[orion-update] Active slot: $ACTIVE -> staging update into inactive slot $TARGET..."
        mcopy -o -i "$ESP_SPEC" "$NEW_KERNEL" "::${TARGET_K}"
        dd if="$NEW_ROOTFS" of="$IMG" bs=512 seek="$TARGET_SEEK" conv=notrunc,sparse status=none
        flip_slot "$TARGET"
        echo "[orion-update] Atomic switch complete: active_slot=$TARGET (previous slot $ACTIVE preserved for rollback)"
        ;;
    rollback)
        ACTIVE="$(get_active_slot)"
        PREV="B"; [ "$ACTIVE" = "B" ] && PREV="A"
        flip_slot "$PREV"
        echo "[orion-update] Rolled back: active_slot=$PREV (from $ACTIVE)"
        ;;
    *)
        echo "ERROR: Unknown command '$CMD'"
        exit 2
        ;;
esac
