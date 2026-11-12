#!/usr/bin/env bash
#
# build.sh — Full build wrapper for ORION
#
# Builds the cross-compiler (if needed), kernel, and ISO.
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

PREFIX="$HOME/orion-tools/x86_64-elf"

echo "=== ORION Build ==="

# Step 1: Ensure cross-compiler exists
if [ ! -x "$PREFIX/bin/x86_64-elf-gcc" ]; then
    echo "Cross-compiler not found at $PREFIX"
    echo "Run: ./tools/build-cross.sh"
    echo "Then re-run this script."
    exit 1
fi

echo "Cross-compiler: OK ($PREFIX/bin/x86_64-elf-gcc)"

# Step 2: Build kernel + ISO
echo "Building kernel and ISO..."
make all

echo
echo "=== Build complete ==="
echo "Kernel ELF: iso/boot/kernel.elf"
echo "ISO: iso/orion.iso"
echo "To boot: ./run.sh"
