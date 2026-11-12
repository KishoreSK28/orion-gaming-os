#!/usr/bin/env bash
#
# build-cross.sh — Build pinned x86_64-elf cross-compiler for ORION
#
# Installs to $HOME/orion-tools/x86_64-elf (configurable via PREFIX).
# Only the build script is versioned; the toolchain itself is not.
#
# Pinned versions (update these and re-run to change toolchain):
#   BINUTILS_VERSION=2.44
#   GCC_VERSION=14.2.0
#
# Requires: build-essential, wget, xz-utils, libgmp-dev, libmpfr-dev,
#           libmpc-dev, bison, flex, texinfo
#
set -euo pipefail

PREFIX="${PREFIX:-$HOME/orion-tools/x86_64-elf}"
TARGET=x86_64-elf
BINUTILS_VERSION=2.44
GCC_VERSION=12.4.0

# Persistent source directory (survives timeouts, supports resume)
SRC_DIR="${SRC_DIR:-$HOME/orion-cross-src}"
mkdir -p "$SRC_DIR"

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

PARALLEL="${JOBS:-$(nproc)}"

echo "=== ORION Cross-Compiler Builder ==="
echo "Target: $TARGET"
echo "Prefix: $PREFIX"
echo "Binutils: $BINUTILS_VERSION"
echo "GCC: $GCC_VERSION"
echo "Jobs: $PARALLEL"
echo

mkdir -p "$PREFIX"
export PATH="$PREFIX/bin:$PATH"

# ------------------------------------------------------------------
# Dependencies check
# ------------------------------------------------------------------
for cmd in wget tar xz make gcc g++ bison flex makeinfo; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: '$cmd' not found. Install build dependencies first."
        echo "  apt install build-essential wget xz-utils bison flex texinfo"
        exit 1
    fi
done

# ------------------------------------------------------------------
# Download sources
# ------------------------------------------------------------------
download() {
    local name="$1" url="$2" file="$3"
    local src_path="$SRC_DIR/$file"
    if [ -f "$WORK_DIR/$file" ]; then
        echo "[skip] $name archive already present in work dir"
    elif [ -f "$src_path" ]; then
        echo "[copy] $name from $SRC_DIR"
        cp "$src_path" "$WORK_DIR/$file"
    else
        echo "[get] $name"
        wget -c "$url" -O "$WORK_DIR/$file"
    fi
}

download binutils \
    "https://ftp.gnu.org/gnu/binutils/binutils-${BINUTILS_VERSION}.tar.xz" \
    "binutils-${BINUTILS_VERSION}.tar.xz"

download gcc \
    "https://ftp.gnu.org/gnu/gcc/gcc-${GCC_VERSION}/gcc-${GCC_VERSION}.tar.xz" \
    "gcc-${GCC_VERSION}.tar.xz"

# ------------------------------------------------------------------
# Extract
# ------------------------------------------------------------------
echo
echo "[extract] binutils"
tar -xf "$WORK_DIR/binutils-${BINUTILS_VERSION}.tar.xz" -C "$WORK_DIR"

echo "[extract] gcc"
tar -xf "$WORK_DIR/gcc-${GCC_VERSION}.tar.xz" -C "$WORK_DIR"

# ------------------------------------------------------------------
# Build binutils
# ------------------------------------------------------------------
echo
echo "[build] binutils $BINUTILS_VERSION"
mkdir -p "$WORK_DIR/build-binutils"
pushd "$WORK_DIR/build-binutils" >/dev/null
../"binutils-${BINUTILS_VERSION}"/configure \
    --target="$TARGET" \
    --prefix="$PREFIX" \
    --with-sysroot \
    --disable-nls \
    --disable-werror \
    --enable-gold=no \
    --enable-plugins=no
make -j"$PARALLEL"
make install-strip
popd >/dev/null

# ------------------------------------------------------------------
# Build GCC (C only, freestanding target, no libstdc++)
#   Uses contrib/download_prerequisites to fetch/build GMP/MPFR/MPC
#   from source, so no system dev packages are required.
# ------------------------------------------------------------------
echo
echo "[build] gcc $GCC_VERSION"
mkdir -p "$WORK_DIR/build-gcc"

# Download gcc prerequisites (gmp, mpfr, mpc sources) into the gcc tree
pushd "$WORK_DIR/gcc-${GCC_VERSION}" >/dev/null
./contrib/download_prerequisites
popd >/dev/null

pushd "$WORK_DIR/build-gcc" >/dev/null
../"gcc-${GCC_VERSION}"/configure \
    --target="$TARGET" \
    --prefix="$PREFIX" \
    --without-headers \
    --with-newlib \
    --enable-languages=c \
    --disable-multilib \
    --disable-nls \
    --disable-werror \
    --disable-shared \
    --disable-libssp \
    --disable-libgomp \
    --disable-libatomic \
    --disable-libquadmath \
    --disable-libvtv
make -j"$PARALLEL" all-gcc
make install-gcc
popd >/dev/null

# ------------------------------------------------------------------
# Verify
# ------------------------------------------------------------------
echo
echo "[verify]"
"$TARGET-gcc" --version | head -1
"$TARGET-ld" --version | head -1
echo
echo "Cross-compiler installed at: $PREFIX"
echo "Add to PATH: export PATH=\$HOME/orion-tools/x86_64-elf/bin:\$PATH"
