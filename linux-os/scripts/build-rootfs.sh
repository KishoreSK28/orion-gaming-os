#!/usr/bin/env bash
#
# build-rootfs.sh — Build a persistent ext4 gaming rootfs image for ORION
#
# Uses mkfs.ext4 -d so no root/sudo or loop mount is required.
# Outputs: linux-os/build/orion-rootfs.ext4
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
ROOTFS="$BUILD_DIR/rootfs-tree"
OUT_IMG="$BUILD_DIR/orion-rootfs.ext4"
IMG_SIZE_MB="${IMG_SIZE_MB:-512}"
export PATH="/usr/games:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin:$PATH"

BUSYBOX_BIN="$(command -v busybox || true)"
MKFS_EXT4="$(command -v mkfs.ext4 || echo /usr/sbin/mkfs.ext4)"

if [ -z "$BUSYBOX_BIN" ]; then
    echo "ERROR: busybox not found."
    exit 1
fi
if [ ! -x "$MKFS_EXT4" ]; then
    echo "ERROR: mkfs.ext4 not found."
    exit 1
fi

copy_with_libs() {
    local bin="$1" dest_rel="$2"
    mkdir -p "$ROOTFS$(dirname "$dest_rel")"
    cp -L "$bin" "$ROOTFS$dest_rel"
    chmod 755 "$ROOTFS$dest_rel"
    if ldd "$bin" >/dev/null 2>&1; then
        while IFS= read -r lib; do
            if [ -n "$lib" ] && [ -f "$lib" ]; then
                local d="$ROOTFS$(dirname "$lib")"
                mkdir -p "$d"
                [ -e "$d/$(basename "$lib")" ] || cp -L "$lib" "$d/"
            fi
        done < <(ldd "$bin" | awk '{for (i=1; i<=NF; i++) if ($i ~ /^\//) print $i}')
    fi
}

rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"/{bin,sbin,usr/bin,usr/sbin,usr/lib,usr/share/vulkan/icd.d,etc/udev/rules.d,proc,sys,dev,dev/pts,dev/shm,dev/binderfs,tmp,run,var,home/orion,games,saves}
chmod 1777 "$ROOTFS/tmp"

# 1. Core BusyBox userspace
copy_with_libs "$BUSYBOX_BIN" "/bin/busybox"
for applet in sh ash mount umount mkdir mknod chmod cat echo grep uname ls ps poweroff reboot sleep unshare rm mv cp expr wc tr head tail id hostname; do
    ln -sf /bin/busybox "$ROOTFS/bin/$applet"
done

# 2. ORION native tools (orion-sandbox, orion-run)
for tool in orion-sandbox orion-run; do
    if [ -x "$BUILD_DIR/$tool" ]; then
        copy_with_libs "$BUILD_DIR/$tool" "/usr/bin/$tool"
    fi
done

# 3. Graphics / Vulkan / Audio stack (copy available host libs & ICDs cleanly)
if [ -f /usr/lib/x86_64-linux-gnu/libvulkan.so.1 ]; then
    copy_with_libs /usr/lib/x86_64-linux-gnu/libvulkan.so.1 /usr/lib/x86_64-linux-gnu/libvulkan.so.1
fi
if [ -d /usr/share/vulkan/icd.d ]; then
    for icd_name in lvp_icd.json virtio_icd.json radeon_icd.json intel_icd.json; do
        icd_json="/usr/share/vulkan/icd.d/$icd_name"
        if [ -f "$icd_json" ]; then
            cp "$icd_json" "$ROOTFS/usr/share/vulkan/icd.d/"
            icd_lib="$(grep '"library_path"' "$icd_json" | sed -E 's/.*"library_path"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/' | head -n 1 || true)"
            if [ -n "$icd_lib" ]; then
                if [ -f "$icd_lib" ]; then
                    copy_with_libs "$icd_lib" "$icd_lib"
                elif [ -f "/usr/lib/x86_64-linux-gnu/$icd_lib" ]; then
                    copy_with_libs "/usr/lib/x86_64-linux-gnu/$icd_lib" "/usr/lib/x86_64-linux-gnu/$icd_lib"
                fi
            fi
        fi
    done
fi
for opt_bin in gamescope vkcube vulkaninfo; do
    if command -v "$opt_bin" >/dev/null 2>&1; then
        copy_with_libs "$(command -v "$opt_bin")" "/usr/bin/$opt_bin"
    fi
done

# 4. Controller udev rules & OS metadata
cp "$OS_DIR/config/60-orion-controllers.rules" "$ROOTFS/etc/udev/rules.d/60-orion-controllers.rules"

cat > "$ROOTFS/etc/os-release" <<'EOF'
NAME="ORION Gaming OS"
ID=orion
VERSION="0.2-dev (Phase 2)"
PRETTY_NAME="ORION Gaming OS 0.2-dev"
EOF

cat > "$ROOTFS/etc/hostname" <<'EOF'
orion
EOF

cat > "$ROOTFS/etc/passwd" <<'EOF'
root:x:0:0:root:/root:/bin/sh
orion:x:1000:1000:ORION Gamer:/home/orion:/bin/sh
EOF

cat > "$ROOTFS/etc/group" <<'EOF'
root:x:0:
video:x:44:orion
render:x:105:orion
audio:x:29:orion
input:x:104:orion
orion:x:1000:
EOF

# 5. Persistent ORION /sbin/init
cat > "$ROOTFS/sbin/init" <<'EOF'
#!/bin/sh
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export LD_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu:/lib/x86_64-linux-gnu
export HOME=/home/orion

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t securityfs securityfs /sys/kernel/security 2>/dev/null || true
mount -t devtmpfs devtmpfs /dev 2>/dev/null || true
mkdir -p /dev/pts /dev/shm /dev/binderfs
mount -t devpts devpts /dev/pts 2>/dev/null || true
mount -t tmpfs tmpfs /dev/shm 2>/dev/null || true
mount -t tmpfs tmpfs /tmp
mount -t tmpfs tmpfs /run
mount -t binder binder /dev/binderfs 2>/dev/null || true

# Ensure rootfs is read-write
mount -o remount,rw / 2>/dev/null || true

/bin/busybox --install -s /bin 2>/dev/null || true
hostname orion 2>/dev/null || true

# Persistent boot counter on ext4 /saves
COUNT=0
if [ -f /saves/.boot_count ]; then
    COUNT="$(cat /saves/.boot_count 2>/dev/null || echo 0)"
fi
COUNT=$((COUNT + 1))
echo "$COUNT" > /saves/.boot_count

echo "=================================================="
echo "  ORION Gaming OS — Persistent Rootfs (Phase 2)"
echo "=================================================="
echo "Kernel:     $(uname -r) ($(uname -m))"
echo "Rootfs:     ext4 persistent (boot #$COUNT)"
echo

echo "[Phase 2 Subsystem Check]"
[ -e /dev/dri/card0 ] && echo "  [PASS] DRM GPU: $(ls /dev/dri | tr '\n' ' ')" || echo "  [WARN] /dev/dri/card0 missing"
[ -e /dev/ntsync ] && echo "  [PASS] Wine/Proton fast sync: /dev/ntsync" || echo "  [WARN] /dev/ntsync missing"
[ -d /dev/binderfs ] && mount | grep -q binderfs && echo "  [PASS] Android BinderFS mounted" || echo "  [WARN] BinderFS not mounted"
[ -f /usr/lib/x86_64-linux-gnu/libvulkan.so.1 ] && echo "  [PASS] Vulkan loader present (libvulkan.so.1)" || echo "  [WARN] libvulkan.so.1 missing"
[ -f /etc/udev/rules.d/60-orion-controllers.rules ] && echo "  [PASS] Controller udev rules installed" || echo "  [WARN] Controller udev rules missing"
[ -x /usr/bin/gamescope ] && echo "  [PASS] Gamescope compositor installed (/usr/bin/gamescope)" || echo "  [INFO] Gamescope not installed on host (install 'gamescope' + 'mesa-vulkan-drivers' to bundle)"
[ -x /usr/bin/vkcube ] && echo "  [PASS] vkcube installed (/usr/bin/vkcube)" || echo "  [WARN] vkcube missing"
if [ -x /usr/bin/vulkaninfo ]; then
    VK_DEV="$(XDG_RUNTIME_DIR=/tmp /usr/bin/vulkaninfo --summary 2>/dev/null | grep -m1 'deviceName' | sed 's/^[[:space:]]*//' || true)"
    if [ -n "$VK_DEV" ]; then
        echo "  [PASS] Vulkan runtime active ($VK_DEV)"
    else
        echo "  [WARN] vulkaninfo found no Vulkan device"
    fi
fi
[ -x /usr/bin/orion-sandbox ] && echo "  [PASS] orion-sandbox installed" || echo "  [FAIL] orion-sandbox missing"
[ -x /usr/bin/orion-run ] && echo "  [PASS] orion-run installed" || echo "  [FAIL] orion-run missing"

# Live in-QEMU orion-sandbox test (exercises real kernel namespaces + Landlock!)
if [ -x /usr/bin/orion-sandbox ]; then
    mkdir -p /games/demo /saves/demo
    echo "ORION_SANDBOX_QEMU_OK" > /games/demo/asset.txt
    SB_OUT="$(/usr/bin/orion-sandbox --game-dir /games/demo --save-dir /saves/demo -- /bin/cat /games/demo/asset.txt 2>&1 || true)"
    if [ "$SB_OUT" = "ORION_SANDBOX_QEMU_OK" ]; then
        echo "  [PASS] Live in-QEMU orion-sandbox (Landlock + user/net namespaces)"
    else
        echo "  [WARN] In-QEMU orion-sandbox output: $SB_OUT"
    fi
fi

echo
echo "ORION_ROOTFS_BOOT_OK"

if grep -q 'orion.test=1' /proc/cmdline; then
    echo "[TEST MODE] Phase 2 rootfs verification complete. Syncing & powering off..."
    sync
    poweroff -f
fi

echo "Welcome to ORION Gaming OS shell (type 'poweroff -f' to exit QEMU)."
exec /bin/sh
EOF
chmod 755 "$ROOTFS/sbin/init"

# Create sparse ext4 image populated from $ROOTFS (no root/sudo needed!)
rm -f "$OUT_IMG"
truncate -s "${IMG_SIZE_MB}M" "$OUT_IMG"
"$MKFS_EXT4" -q -F -L ORION_ROOT -d "$ROOTFS" "$OUT_IMG"

echo "=== Persistent ext4 rootfs built: $OUT_IMG (${IMG_SIZE_MB}M sparse, actual: $(du -h "$OUT_IMG" | cut -f1)) ==="
