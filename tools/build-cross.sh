#!/usr/bin/env bash
#
# build-cross.sh — Set up ORION cross-compiler toolchain
#
# ORION uses clang as its cross-compiler for x86_64-elf targets.
# Clang natively supports cross-compilation without needing to build
# GCC from source, avoiding host compiler incompatibility issues.
#
# Toolchain (pinned):
#   CLANG_VERSION=21  (from /usr/bin/clang-21)
#   LLD_VERSION=21    (from /usr/bin/ld.lld-21)
#   NASM              (from /usr/bin/nasm)
#
# The toolchain itself is not committed to git; only this build script
# documents the pinned versions and setup steps.
#
set -euo pipefail

PREFIX="${PREFIX:-$HOME/orion-tools/x86_64-elf}"
CLANG_BIN="clang-21"
LLD_BIN="ld.bfd"        # system bfd linker (works for ELF64 x86-64)
NASM_BIN="nasm"

echo "=== ORION Cross-Compiler Setup ==="
echo "Prefix: $PREFIX"
echo "Clang: $CLANG_BIN"
echo "Linker: $LLD_BIN (system bfd ld)"
echo "NASM: $NASM_BIN"
echo

# Verify required tools are available
for tool in "$CLANG_BIN" "$NASM_BIN"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "ERROR: '$tool' not found. Install required packages:"
        echo "  apt install clang nasm binutils"
        exit 1
    fi
done

# Create toolchain wrapper scripts so the Makefile can use
# x86_64-elf-gcc, x86_64-elf-ld, x86_64-elf-as, x86_64-elf-objcopy
# just like a traditional cross-compiler toolchain.
mkdir -p "$PREFIX/bin"

cat > "$PREFIX/bin/x86_64-elf-gcc" <<EOF
#!/usr/bin/env bash
exec /usr/bin/$CLANG_BIN -target x86_64-elf \
    -ffreestanding -fno-stack-protector -mno-red-zone \
    -static-libgcc -nostdinc -nostdlib \
    "\$@"
EOF
chmod +x "$PREFIX/bin/x86_64-elf-gcc"

cat > "$PREFIX/bin/x86_64-elf-g++" <<EOF
#!/usr/bin/env bash
exec /usr/bin/clang++-21 -target x86_64-elf \
    -ffreestanding -fno-stack-protector -mno-red-zone \
    -static-libstdc++ -nostdinc -nostdlib \
    "\$@"
EOF
chmod +x "$PREFIX/bin/x86_64-elf-g++"

cat > "$PREFIX/bin/x86_64-elf-ld" <<EOF
#!/usr/bin/env bash
exec /usr/bin/x86_64-linux-gnu-ld "\$@"
EOF
chmod +x "$PREFIX/bin/x86_64-elf-ld"

cat > "$PREFIX/bin/x86_64-elf-as" <<EOF
#!/usr/bin/env bash
exec /usr/bin/$CLANG_BIN -target x86_64-elf -x assembler -c -no-integrated-as "\$@"
EOF
chmod +x "$PREFIX/bin/x86_64-elf-as"

# NASM is used for .asm files directly, but provide a wrapper for consistency
cat > "$PREFIX/bin/x86_64-elf-nasm" <<EOF
#!/usr/bin/env bash
exec /usr/bin/$NASM_BIN "\$@"
EOF
chmod +x "$PREFIX/bin/x86_64-elf-nasm"

# objcopy wrapper — use llvm-objcopy if available, otherwise fall back
if command -v llvm-objcopy-21 >/dev/null 2>&1; then
    cat > "$PREFIX/bin/x86_64-elf-objcopy" <<EOF
#!/usr/bin/env bash
exec /usr/bin/llvm-objcopy-21 "\$@"
EOF
    chmod +x "$PREFIX/bin/x86_64-elf-objcopy"
elif command -v objcopy >/dev/null 2>&1; then
    ln -sf "$(command -v objcopy)" "$PREFIX/bin/x86_64-elf-objcopy"
fi

# ranlib, strip, nm wrappers
for tool in ranlib strip nm; do
    if command -v "llvm-$tool-21" >/dev/null 2>&1; then
        ln -sf "$(command -v "llvm-$tool-21")" "$PREFIX/bin/x86_64-elf-$tool"
    elif command -v "$tool" >/dev/null 2>&1; then
        ln -sf "$(command -v "$tool")" "$PREFIX/bin/x86_64-elf-$tool"
    fi
done

echo
echo "Cross-compiler toolchain installed at: $PREFIX"
echo
echo "Wrapper tools created:"
ls -1 "$PREFIX/bin/" | sed 's/^/  /'
echo
echo "Add to PATH: export PATH=$PREFIX/bin:\$PATH"
echo
echo "Verify: x86_64-elf-gcc --version"
