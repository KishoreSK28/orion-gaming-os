#!/usr/bin/env bash
#
# build-desktop-rootfs.sh — Build full Phase 7B/7C daily-driver ORION Gaming OS rootfs
#
# Uses mmdebstrap (rootless, staging in /tmp so unprivileged subuids never hit
# /home/$USER traversal permissions) to construct a full Debian-based gaming
# userspace with:
#   - systemd, NetworkManager, PipeWire, BlueZ, Mesa Vulkan, Gamescope
#   - Wayfire (GPU Kawase frosted-glass blur), Chromium, ORION Glass Shell
#   - ORION core: orion-sandbox, orion-run, orion-hub, controller udev rules
#   - Multi-format runtimes: Wine + DXVK, RetroArch + open-source libretro cores
#
# Usage:
#   ./linux-os/scripts/build-desktop-rootfs.sh --dry-run
#   ./linux-os/scripts/build-desktop-rootfs.sh
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
OUT_IMG="$BUILD_DIR/orion-desktop-rootfs.ext4"

SUITE="${ORION_DEBIAN_SUITE:-trixie}"
MIRROR="${ORION_DEBIAN_MIRROR:-http://deb.debian.org/debian}"
IMG_SIZE_MB="${DESKTOP_IMG_SIZE_MB:-6144}"
DRY_RUN=0

if [ "${1:-}" = "--dry-run" ]; then
    DRY_RUN=1
fi

CORE_PKGS=(
    systemd systemd-sysv udev dbus adduser kmod
    udisks2 exfatprogs ntfs-3g btrfs-progs dosfstools e2fsprogs nvme-cli
    network-manager wpasupplicant iw rfkill iproute2 iputils-ping
    bluez bluez-tools
    pipewire pipewire-pulse pipewire-alsa wireplumber alsa-utils
    firmware-linux-free firmware-amd-graphics firmware-misc-nonfree
    firmware-realtek firmware-iwlwifi firmware-mediatek firmware-sof-signed
    mesa-vulkan-drivers mesa-va-drivers vulkan-tools
    wayfire waybar wlr-randr kanshi wl-clipboard swaybg foot
    firefox-esr chromium thunar thunar-archive-plugin xarchiver
    gvfs gvfs-backends mousepad pavucontrol grim slurp
    polkitd lxpolkit greetd tuigreet swaylock sudo tzdata python3
    ca-certificates curl
)

MULTIMEDIA_PKGS=(
    gstreamer1.0-plugins-base gstreamer1.0-plugins-good
    gstreamer1.0-plugins-bad gstreamer1.0-libav
    ffmpeg mpv v4l-utils
)

RUNTIME_PKGS=(
    wine dxvk
    retroarch libretro-nestopia libretro-mgba libretro-gambatte
)

ALL_PKGS=("${CORE_PKGS[@]}" "${MULTIMEDIA_PKGS[@]}" "${RUNTIME_PKGS[@]}")
PKG_CSV="$(IFS=,; echo "${ALL_PKGS[*]}")"

if [ "$DRY_RUN" = "1" ]; then
    echo "=== ORION Phase 7B/7C Desktop Rootfs Build Plan ==="
    echo "Suite:      $SUITE ($MIRROR)"
    echo "Image:      $OUT_IMG (${IMG_SIZE_MB}M ext4)"
    echo "Compositor: Wayfire (Kawase glass blur) + Hyprland config"
    echo "Packages:   ${#ALL_PKGS[@]} packages ($PKG_CSV)"
    echo "ORION bins: orion-sandbox, orion-run, orion-hub, orion-session"
    echo "Optional:   waydroid (.apk), rpcs3 (PS3 .pkg), shadps4 (PS4 .pkg)"
    echo "ORION_DESKTOP_PLAN_OK"
    exit 0
fi

if ! command -v mmdebstrap >/dev/null 2>&1; then
    echo "ERROR: 'mmdebstrap' is not installed."
    echo "Install: sudo apt-get install -y mmdebstrap"
    exit 1
fi

mkdir -p "$BUILD_DIR"

# Stage inside /tmp so mmdebstrap's unprivileged subuid can traverse the path
STAGE_DIR="$(mktemp -d /tmp/orion-desktop-XXXXXX)"
chmod 755 "$STAGE_DIR"
ROOTFS_TAR="$BUILD_DIR/desktop-rootfs.tar"
STAGE_TAR="$STAGE_DIR/rootfs.tar"
ROOTFS="$STAGE_DIR/tree"
trap 'rm -rf "$STAGE_DIR"' EXIT

if [ ! -f "$ROOTFS_TAR" ] || [ "${REBUILD_TAR:-0}" = "1" ]; then
    echo "=== Bootstrapping ORION Desktop Rootfs ($SUITE via mmdebstrap) ==="
    mmdebstrap \
        --variant=minbase \
        --components="main contrib non-free non-free-firmware" \
        --include="$PKG_CSV" \
        --customize-hook='chroot "$1" useradd -m -u 1000 -s /bin/bash -G video,render,audio,input orion || true' \
        --customize-hook='echo "orion" > "$1/etc/hostname"' \
        "$SUITE" "$STAGE_TAR" "$MIRROR"
    mv "$STAGE_TAR" "$ROOTFS_TAR"
else
    echo "=== Reusing cached $ROOTFS_TAR (set REBUILD_TAR=1 to re-download) ==="
fi

echo "=== Extracting rootfs & installing ORION Glass Desktop overlay ==="
mkdir -p "$ROOTFS"
# Exclude /dev/* device nodes (unprivileged tar cannot mknod; kernel mounts devtmpfs at boot)
tar --exclude='./dev/*' -xf "$ROOTFS_TAR" -C "$ROOTFS"
mkdir -p "$ROOTFS/dev"

mkdir -p "$ROOTFS"/{usr/bin,etc/orion,etc/sysctl.d,etc/udev/rules.d,etc/systemd/system,etc/systemd/system/graphical.target.wants,var/lib/orion/runtimes,var/log/orion,games,saves}
chmod 1777 "$ROOTFS/var/log/orion"
cp "$BUILD_DIR/orion-sandbox" "$ROOTFS/usr/bin/orion-sandbox"
cp "$BUILD_DIR/orion-run"     "$ROOTFS/usr/bin/orion-run"
cp "$OS_DIR/hub/orion-hub.py" "$ROOTFS/usr/bin/orion-hub"
cp "$OS_DIR/desktop/orion-session.sh" "$ROOTFS/usr/bin/orion-session"
chmod 755 "$ROOTFS/usr/bin/"{orion-sandbox,orion-run,orion-hub,orion-session}

cp "$OS_DIR/desktop/wayfire.ini"    "$ROOTFS/etc/orion/wayfire.ini"
cp "$OS_DIR/desktop/wayfire-vm.ini" "$ROOTFS/etc/orion/wayfire-vm.ini"
cp "$OS_DIR/desktop/hyprland.conf" "$ROOTFS/etc/orion/hyprland.conf"
cp "$OS_DIR/desktop/waybar-config.json" "$ROOTFS/etc/orion/waybar-config.json"
cp "$OS_DIR/desktop/waybar-style.css"   "$ROOTFS/etc/orion/waybar-style.css"
mkdir -p "$ROOTFS/etc/orion/menus" "$ROOTFS/etc/greetd"
cp "$OS_DIR/desktop/menus/"*.xml        "$ROOTFS/etc/orion/menus/"
cp "$OS_DIR/desktop/greetd-config.toml" "$ROOTFS/etc/greetd/config.toml"
cp "$OS_DIR/config/99-orion-gaming.conf" "$ROOTFS/etc/sysctl.d/99-orion-gaming.conf"
cp "$OS_DIR/config/60-orion-controllers.rules" "$ROOTFS/etc/udev/rules.d/"
cp "$OS_DIR/config/60-orion-ntsync.rules" "$ROOTFS/etc/udev/rules.d/"
cp "$OS_DIR/config/orion-game.slice" "$ROOTFS/etc/systemd/system/"
cp "$OS_DIR/config/orion-background.slice" "$ROOTFS/etc/systemd/system/"
cp "$OS_DIR/tools/orion-gamemode.sh" "$ROOTFS/usr/bin/orion-gamemode"
cp "$OS_DIR/tools/orion-hw-test.sh"  "$ROOTFS/usr/bin/orion-hw-test"
chmod 755 "$ROOTFS/usr/bin/orion-gamemode" "$ROOTFS/usr/bin/orion-hw-test"
cp "$OS_DIR/desktop/orion-shell.service" "$ROOTFS/etc/systemd/system/orion-shell.service"

# Enable NetworkManager & Bluetooth daemons on boot for bare-metal Wi-Fi/Ethernet/BT
mkdir -p "$ROOTFS/etc/systemd/system/multi-user.target.wants"
[ -f "$ROOTFS/lib/systemd/system/NetworkManager.service" ] && \
    ln -sf /lib/systemd/system/NetworkManager.service \
        "$ROOTFS/etc/systemd/system/multi-user.target.wants/NetworkManager.service"
[ -f "$ROOTFS/lib/systemd/system/bluetooth.service" ] && \
    ln -sf /lib/systemd/system/bluetooth.service \
        "$ROOTFS/etc/systemd/system/multi-user.target.wants/bluetooth.service"

# Copy compiled Linux kernel modules (Wi-Fi, Ethernet, BT, Audio, GPU) if provided
if [ -n "${LINUX_MODULES_DIR:-}" ] && [ -d "$LINUX_MODULES_DIR" ]; then
    echo "=== Installing kernel modules from $LINUX_MODULES_DIR ==="
    mkdir -p "$ROOTFS/lib/modules"
    cp -a "$LINUX_MODULES_DIR"/* "$ROOTFS/lib/modules/"
fi

# Disable serial login prompt so OS boots straight into the GUI First-Boot Setup (OOBE)
ln -sf /dev/null "$ROOTFS/etc/systemd/system/serial-getty@ttyS0.service"
# Mask seatd so libseat uses systemd-logind cleanly (prevents /run/seatd.sock EACCES)
ln -sf /dev/null "$ROOTFS/etc/systemd/system/seatd.service"

# Configure automatic passwordless login on tty1 as user 'orion' (sets up logind seat + DRM)
mkdir -p "$ROOTFS/etc/systemd/system/getty@tty1.service.d"
cat > "$ROOTFS/etc/systemd/system/getty@tty1.service.d/autologin.conf" <<'EOF'
[Service]
ExecStart=
ExecStart=-/sbin/agetty --autologin orion --noclear %I $TERM
EOF

# Security: lock root account by default and never ship a hardcoded password.
# Pass ORION_DEV_PASSWORD=... explicitly only for local debugging builds.
if [ -f "$ROOTFS/etc/shadow" ]; then
    sed -i 's|^root:[^:]*:|root:!:|' "$ROOTFS/etc/shadow"
    if [ -n "${ORION_DEV_PASSWORD:-}" ]; then
        ORION_HASH="$(openssl passwd -6 "$ORION_DEV_PASSWORD")"
        sed -i "s|^orion:[^:]*:|orion:${ORION_HASH}:|" "$ROOTFS/etc/shadow"
    else
        sed -i 's|^orion:[^:]*:|orion:!:|' "$ROOTFS/etc/shadow"
    fi
fi

# Auto-launch Wayfire Liquid-Glass desktop + ORION First-Boot UI Setup (OOBE) on tty1
mkdir -p "$ROOTFS/home/orion"
cat > "$ROOTFS/home/orion/.bash_profile" <<'EOF'
if [ -z "${WAYLAND_DISPLAY:-}" ] && [ "$(tty)" = "/dev/tty1" ]; then
    exec /usr/bin/orion-session --launch-compositor
fi
EOF
chmod 644 "$ROOTFS/home/orion/.bash_profile"
chmod 755 "$ROOTFS/home/orion"

echo "=== Packing persistent ext4 image ($OUT_IMG) ==="
MKFS_EXT4="$(command -v mkfs.ext4 || echo /usr/sbin/mkfs.ext4)"
rm -f "$OUT_IMG"
truncate -s "${IMG_SIZE_MB}M" "$OUT_IMG"
"$MKFS_EXT4" -q -F -L ORION_ROOT -d "$ROOTFS" "$OUT_IMG"

echo "=== ORION Desktop Rootfs built: $OUT_IMG ($(du -h "$OUT_IMG" | cut -f1)) ==="
