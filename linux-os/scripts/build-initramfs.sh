#!/usr/bin/env bash
#
# build-initramfs.sh — Build a minimal BusyBox initramfs for ORION Gaming OS
#
# Outputs: linux-os/build/initramfs.cpio.gz
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
ROOTFS="$BUILD_DIR/initramfs-root"
OUT_IMG="$BUILD_DIR/initramfs.cpio.gz"

BUSYBOX_BIN="$(command -v busybox || true)"
if [ -z "$BUSYBOX_BIN" ]; then
    echo "ERROR: busybox not found. Install busybox or busybox-static."
    exit 1
fi

rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"/{bin,sbin,usr/bin,usr/sbin,proc,sys,dev,tmp,run,etc,lib,lib64,dev/binderfs}

# Copy busybox
cp "$BUSYBOX_BIN" "$ROOTFS/bin/busybox"
chmod 755 "$ROOTFS/bin/busybox"

# Copy ORION tools (orion-sandbox, orion-run) if built
for tool in orion-sandbox orion-run; do
    if [ -x "$BUILD_DIR/$tool" ]; then
        cp "$BUILD_DIR/$tool" "$ROOTFS/usr/bin/$tool"
        chmod 755 "$ROOTFS/usr/bin/$tool"
    fi
done

# If busybox is dynamically linked, copy its shared library dependencies
if ldd "$BUSYBOX_BIN" >/dev/null 2>&1; then
    while IFS= read -r lib; do
        if [ -n "$lib" ] && [ -f "$lib" ]; then
            dest_dir="$ROOTFS$(dirname "$lib")"
            mkdir -p "$dest_dir"
            cp -L "$lib" "$dest_dir/"
        fi
    done < <(ldd "$BUSYBOX_BIN" | awk '{for (i=1; i<=NF; i++) if ($i ~ /^\//) print $i}')
fi

# Create essential symlinks so /init works cleanly before --install
for applet in sh ash mount umount mkdir mknod chmod cat echo grep uname ls ps poweroff reboot sleep unshare; do
    ln -sf /bin/busybox "$ROOTFS/bin/$applet"
done

# Write ORION /init script
cat > "$ROOTFS/init" <<'EOF'
#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t securityfs securityfs /sys/kernel/security 2>/dev/null || true
mount -t devtmpfs devtmpfs /dev 2>/dev/null || true
mount -t tmpfs tmpfs /tmp
mount -t tmpfs tmpfs /run

# Install remaining busybox applets
/bin/busybox --install -s /bin 2>/dev/null || true

clear 2>/dev/null || true
echo "=================================================="
echo "  ORION Gaming OS — Linux Kernel Phase 1 Boot"
echo "=================================================="
echo "Kernel: $(uname -a)"
echo

echo "[Capability Audit]"
# 1. Namespaces
if [ -d /proc/self/ns ]; then
    echo "  [PASS] Namespaces: $(ls /proc/self/ns | tr '\n' ' ')"
else
    echo "  [FAIL] Namespaces not available"
fi

# 2. Seccomp
if grep -q '^Seccomp:' /proc/self/status 2>/dev/null; then
    echo "  [PASS] Seccomp supported"
else
    echo "  [WARN] Seccomp not detected in /proc/self/status"
fi

# 3. Landlock LSM
if [ -f /sys/kernel/security/lsm ]; then
    LSM_LIST="$(cat /sys/kernel/security/lsm)"
    echo "  [INFO] Active LSMs: $LSM_LIST"
    if echo "$LSM_LIST" | grep -q "landlock"; then
        echo "  [PASS] Landlock LSM active"
    else
        echo "  [WARN] Landlock not in active LSM list"
    fi
else
    echo "  [WARN] /sys/kernel/security/lsm not mounted"
fi

# 4. Android BinderFS (for Waydroid / .apk)
mkdir -p /dev/binderfs
if mount -t binder binder /dev/binderfs 2>/dev/null; then
    echo "  [PASS] BinderFS mounted (Android/Waydroid ready)"
else
    echo "  [WARN] BinderFS unavailable (enable CONFIG_ANDROID_BINDERFS for .apk)"
fi

# 5. NTSYNC (for Wine/Proton)
if [ -e /dev/ntsync ]; then
    echo "  [PASS] /dev/ntsync present (Wine/Proton fast sync)"
else
    echo "  [INFO] /dev/ntsync not present (optional; Linux 6.14+)"
fi

# 6. DRM / GPU
if [ -d /dev/dri ]; then
    echo "  [PASS] DRM devices: $(ls /dev/dri | tr '\n' ' ')"
else
    echo "  [INFO] No /dev/dri devices detected yet"
fi

echo
echo "ORION_LINUX_BOOT_OK"

# Automated test mode: shut down cleanly
if grep -q 'orion.test=1' /proc/cmdline; then
    echo "[TEST MODE] Boot verification complete. Powering off..."
    poweroff -f
fi

echo "Dropping to ORION rescue shell (type 'poweroff -f' to exit QEMU)."
exec /bin/sh
EOF

chmod 755 "$ROOTFS/init"

# Pack initramfs
(cd "$ROOTFS" && find . -print0 | cpio --null -ov --format=newc 2>/dev/null | gzip -9 > "$OUT_IMG")

echo "=== Initramfs built: $OUT_IMG ($(du -h "$OUT_IMG" | cut -f1)) ==="
