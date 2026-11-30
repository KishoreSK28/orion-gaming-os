#!/usr/bin/env bash
#
# build-kernel.sh — Configure and build a Linux kernel for ORION Gaming OS
#
# Usage:
#   LINUX_SRC=/path/to/linux ./linux-os/scripts/build-kernel.sh
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
KBUILD_OUT="$BUILD_DIR/kbuild"
FRAGMENT="$OS_DIR/config/orion-gaming.fragment"
LINUX_SRC="${LINUX_SRC:-$OS_DIR/src/linux}"
JOBS="${JOBS:-$(nproc)}"

if [ ! -d "$LINUX_SRC" ] || [ ! -f "$LINUX_SRC/Makefile" ]; then
    echo "ERROR: Linux kernel source not found at: $LINUX_SRC"
    echo
    echo "Pass your Linux kernel source directory via LINUX_SRC, for example:"
    echo "  LINUX_SRC=/path/to/linux $0"
    exit 1
fi

mkdir -p "$KBUILD_OUT"

echo "=== ORION Gaming OS — Kernel Build ==="
echo "Source:   $LINUX_SRC"
echo "Output:   $KBUILD_OUT"
echo "Fragment: $FRAGMENT"
echo "Jobs:     $JOBS"
echo

# Start from x86_64_defconfig if no .config exists yet
if [ ! -f "$KBUILD_OUT/.config" ]; then
    make -C "$LINUX_SRC" O="$KBUILD_OUT" ARCH=x86_64 x86_64_defconfig
fi

# Merge ORION gaming + sandbox + Waydroid config fragment
ARCH=x86_64 "$LINUX_SRC/scripts/kconfig/merge_config.sh" \
    -m -O "$KBUILD_OUT" "$KBUILD_OUT/.config" "$FRAGMENT"

make -C "$LINUX_SRC" O="$KBUILD_OUT" ARCH=x86_64 olddefconfig

# Build bzImage
make -C "$LINUX_SRC" O="$KBUILD_OUT" ARCH=x86_64 -j"$JOBS" bzImage

cp "$KBUILD_OUT/arch/x86/boot/bzImage" "$BUILD_DIR/bzImage"
echo
echo "=== Kernel built successfully: $BUILD_DIR/bzImage ==="
