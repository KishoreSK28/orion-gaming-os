#!/usr/bin/env bash
#
# build-uefi-image.sh — Build a rootless GPT UEFI A/B disk image for ORION
#
# Layout (1 MiB aligned, sparse):
#   p1: ESP          (FAT32,  64 MiB) — Limine BOOTX64.EFI, limine.conf, vmlinuz-a/b
#   p2: ORION_ROOT_A (ext4,  512 MiB) — Active OS Slot A
#   p3: ORION_ROOT_B (ext4,  512 MiB) — Standby OS Slot B (atomic update target)
#   p4: ORION_DATA   (ext4,   64 MiB) — Persistent user saves/config across updates
#
# Never touches host disks or partitions. Requires zero root/sudo.
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$OS_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"

KERNEL_IMAGE="${KERNEL_IMAGE:-$BUILD_DIR/bzImage}"
ROOTFS_IMG="${ROOTFS_IMG:-$BUILD_DIR/orion-rootfs.ext4}"
LIMINE_EFI="${LIMINE_EFI:-$REPO_ROOT/boot/limine/BOOTX64.EFI}"
OUT_IMG="${OUT_IMG:-$BUILD_DIR/orion-uefi.img}"
ORION_TEST="${ORION_TEST:-0}"
ACTIVE_SLOT="${ACTIVE_SLOT:-A}"

for req in "$KERNEL_IMAGE" "$ROOTFS_IMG" "$LIMINE_EFI"; do
    if [ ! -f "$req" ]; then
        echo "ERROR: Required file missing: $req"
        exit 1
    fi
done

SGDISK="$(command -v sgdisk || echo /usr/sbin/sgdisk)"
MKFS_VFAT="$(command -v mkfs.vfat || echo /usr/sbin/mkfs.vfat)"
MKFS_EXT4="$(command -v mkfs.ext4 || echo /usr/sbin/mkfs.ext4)"

# Auto-size A/B rootfs partitions to fit ROOTFS_IMG (minimum 512 MiB)
ROOTFS_BYTES="$(stat -c%s "$ROOTFS_IMG")"
ROOTFS_MIB="$(( (ROOTFS_BYTES + 1048575) / 1048576 ))"
[ "$ROOTFS_MIB" -lt 512 ] && ROOTFS_MIB=512

# Partition offsets & sizes in 512-byte sectors (1 MiB = 2048 sectors)
P1_START=2048;    P1_SIZE=$((64 * 2048))            # 64 MiB ESP
P2_START=$((P1_START + P1_SIZE)); P2_SIZE=$((ROOTFS_MIB * 2048))   # Slot A
P3_START=$((P2_START + P2_SIZE)); P3_SIZE=$((ROOTFS_MIB * 2048))   # Slot B
P4_START=$((P3_START + P3_SIZE)); P4_SIZE=$((64 * 2048))           # 64 MiB Data
TOTAL_SECTORS=$((P4_START + P4_SIZE + 2048))

ESP_IMG="$BUILD_DIR/esp-fat32.img"
DATA_IMG="$BUILD_DIR/orion-data.ext4"
LIMINE_CONF="$BUILD_DIR/limine-uefi.conf"

DEFAULT_ENTRY=1
[ "$ACTIVE_SLOT" = "B" ] && DEFAULT_ENTRY=2

EXTRA_CMDLINE=""
[ "$ORION_TEST" = "1" ] && EXTRA_CMDLINE=" orion.test=1"

cat > "$LIMINE_CONF" <<EOF
timeout: 0
default_entry: $DEFAULT_ENTRY
serial: yes

/ORION Gaming OS (Slot A)
    protocol: linux
    kernel_path: boot():/boot/vmlinuz-a
    cmdline: root=PARTLABEL=ORION_ROOT_A rootfstype=ext4 rw rootwait init=/sbin/init console=tty0 console=ttyS0 tsc=reliable${EXTRA_CMDLINE}

/ORION Gaming OS (Slot B)
    protocol: linux
    kernel_path: boot():/boot/vmlinuz-b
    cmdline: root=PARTLABEL=ORION_ROOT_B rootfstype=ext4 rw rootwait init=/sbin/init console=tty0 console=ttyS0 tsc=reliable${EXTRA_CMDLINE}
EOF

# 1. Build FAT32 ESP image (rootless via mkfs.vfat + mtools)
rm -f "$ESP_IMG"
truncate -s 64M "$ESP_IMG"
"$MKFS_VFAT" -F 32 -n ORION_ESP "$ESP_IMG" >/dev/null
mmd -i "$ESP_IMG" ::/EFI ::/EFI/BOOT ::/boot ::/boot/limine
mcopy -i "$ESP_IMG" "$LIMINE_EFI"  ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$ESP_IMG" "$LIMINE_CONF" ::/boot/limine/limine.conf
mcopy -i "$ESP_IMG" "$KERNEL_IMAGE" ::/boot/vmlinuz-a
mcopy -i "$ESP_IMG" "$KERNEL_IMAGE" ::/boot/vmlinuz-b

# 2. Build persistent ORION_DATA partition
rm -f "$DATA_IMG"
truncate -s 64M "$DATA_IMG"
"$MKFS_EXT4" -q -F -L ORION_DATA "$DATA_IMG"

# 3. Assemble GPT disk image with A/B slots
rm -f "$OUT_IMG"
truncate -s $((TOTAL_SECTORS * 512)) "$OUT_IMG"

"$SGDISK" --clear \
    --new=1:${P1_START}:+64M            --typecode=1:ef00 --change-name=1:ORION_ESP \
    --new=2:${P2_START}:+${ROOTFS_MIB}M --typecode=2:8300 --change-name=2:ORION_ROOT_A \
    --new=3:${P3_START}:+${ROOTFS_MIB}M --typecode=3:8300 --change-name=3:ORION_ROOT_B \
    --new=4:${P4_START}:+64M            --typecode=4:8300 --change-name=4:ORION_DATA \
    "$OUT_IMG" >/dev/null

# Write partition images into GPT slots (sparse-preserving)
dd if="$ESP_IMG"    of="$OUT_IMG" bs=512 seek="$P1_START" conv=notrunc,sparse status=none
dd if="$ROOTFS_IMG" of="$OUT_IMG" bs=512 seek="$P2_START" conv=notrunc,sparse status=none
dd if="$ROOTFS_IMG" of="$OUT_IMG" bs=512 seek="$P3_START" conv=notrunc,sparse status=none
dd if="$DATA_IMG"   of="$OUT_IMG" bs=512 seek="$P4_START" conv=notrunc,sparse status=none

echo "=== UEFI A/B disk image built: $OUT_IMG (active slot: $ACTIVE_SLOT, actual: $(du -h "$OUT_IMG" | cut -f1)) ==="
