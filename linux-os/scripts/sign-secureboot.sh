#!/usr/bin/env bash
#
# sign-secureboot.sh — Generate local UEFI Secure Boot keys & sign ORION artifacts
#
# Keys are stored under linux-os/build/keys/ (gitignored; never committed).
# Uses standard OpenSSL RSA-2048/SHA-256 and sbsign (when installed).
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$OS_DIR/.." && pwd)"
BUILD_DIR="$OS_DIR/build"
KEYS_DIR="$BUILD_DIR/keys"

KERNEL_IMAGE="${KERNEL_IMAGE:-$BUILD_DIR/bzImage}"
ROOTFS_IMG="${ROOTFS_IMG:-$BUILD_DIR/orion-rootfs.ext4}"
LIMINE_EFI="${LIMINE_EFI:-$REPO_ROOT/boot/limine/BOOTX64.EFI}"

mkdir -p "$KEYS_DIR"

# 1. Generate local UEFI Secure Boot DB keypair (dev/test key) if absent
if [ ! -f "$KEYS_DIR/orion-db.key" ]; then
    openssl req -new -x509 -newkey rsa:2048 \
        -subj "/CN=ORION Gaming OS Secure Boot DB/" \
        -keyout "$KEYS_DIR/orion-db.key" \
        -out "$KEYS_DIR/orion-db.crt" \
        -days 3650 -nodes -sha256 2>/dev/null
    openssl x509 -in "$KEYS_DIR/orion-db.crt" -outform DER -out "$KEYS_DIR/orion-db.der"
    chmod 600 "$KEYS_DIR/orion-db.key"
fi

# 2. Extract public key & create signed SHA-256 release manifest
openssl x509 -in "$KEYS_DIR/orion-db.crt" -pubkey -noout > "$KEYS_DIR/orion-db.pub"

(
    cd "$BUILD_DIR"
    sha256sum "$(basename "$KERNEL_IMAGE")" "$(basename "$ROOTFS_IMG")" > SHA256SUMS
)
openssl dgst -sha256 -sign "$KEYS_DIR/orion-db.key" -out "$BUILD_DIR/SHA256SUMS.sig" "$BUILD_DIR/SHA256SUMS"
openssl dgst -sha256 -verify "$KEYS_DIR/orion-db.pub" -signature "$BUILD_DIR/SHA256SUMS.sig" "$BUILD_DIR/SHA256SUMS" >/dev/null
echo "[sign-secureboot] Manifest SHA256SUMS signed & verified with ORION DB key"

# 3. Sign EFI binaries with sbsign if installed
if command -v sbsign >/dev/null 2>&1; then
    sbsign --key "$KEYS_DIR/orion-db.key" --cert "$KEYS_DIR/orion-db.crt" \
        --output "$BUILD_DIR/BOOTX64.signed.efi" "$LIMINE_EFI"
    sbsign --key "$KEYS_DIR/orion-db.key" --cert "$KEYS_DIR/orion-db.crt" \
        --output "$BUILD_DIR/bzImage.signed" "$KERNEL_IMAGE"
    echo "[sign-secureboot] PE/COFF EFI binaries signed via sbsign"
else
    echo "[sign-secureboot] INFO: sbsign not installed (install 'sbsigntool' for PE/COFF Secure Boot signing; DB key/cert & signed manifest ready)"
fi
