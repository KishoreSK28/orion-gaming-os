#!/usr/bin/env bash
#
# test_sandbox_and_runner.sh — Automated tests for orion-sandbox & orion-run
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SANDBOX="$OS_DIR/build/orion-sandbox"
RUNNER="$OS_DIR/build/orion-run"

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

PASS=0
FAIL=0

assert_eq() {
    local name="$1" got="$2" want="$3"
    if [ "$got" = "$want" ]; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (got='$got', want='$want')"
        FAIL=$((FAIL + 1))
    fi
}

assert_contains() {
    local name="$1" hay="$2" needle="$3"
    if echo "$hay" | grep -qF -- "$needle"; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (missing '$needle' in '$hay')"
        FAIL=$((FAIL + 1))
    fi
}

echo "=== 1. Universal Binary Format Detection (orion-run --inspect) ==="

mkdir -p "$TMPDIR/fixtures"
printf '\x7fELF\x02\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00' > "$TMPDIR/fixtures/game.elf"
printf '\x7fELF\x02\x01\x01\x00AI\x02\x00\x00\x00\x00\x00'       > "$TMPDIR/fixtures/game.AppImage"
printf 'MZ\x90\x00\x03\x00\x00\x00'                             > "$TMPDIR/fixtures/game.exe"
printf '\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1'                       > "$TMPDIR/fixtures/setup.msi"
printf 'PK\x03\x04\x14\x00\x00\x00'                             > "$TMPDIR/fixtures/game.apk"
printf '\x7fPKG\x00\x00\x00\x01'                                > "$TMPDIR/fixtures/homebrew_ps3.pkg"
printf '\x7fCNT\x00\x00\x00\x01'                                > "$TMPDIR/fixtures/homebrew_ps4.pkg"
printf 'xar!\x00\x1c\x00\x01'                                   > "$TMPDIR/fixtures/macos_app.pkg"
printf 'PK\x03\x04\x14\x00\x00\x00'                             > "$TMPDIR/fixtures/ios_app.ipa"
printf 'NES\x1a\x02\x01\x00\x00'                                > "$TMPDIR/fixtures/homebrew.nes"
printf '\x80\x37\x12\x40\x00\x00\x00\x0f'                       > "$TMPDIR/fixtures/homebrew.z64"
printf '\x00\x00\x00\x00\x00\x00\x00\x00'                       > "$TMPDIR/fixtures/homebrew.gba"

check_fmt() {
    local file="$1" want_fmt="$2" want_backend="$3"
    local out
    out="$("$RUNNER" --inspect "$TMPDIR/fixtures/$file")"
    local fmt backend
    fmt="$(echo "$out" | awk -F= '/^format=/{print $2}')"
    backend="$(echo "$out" | awk -F= '/^backend=/{print $2}')"
    assert_eq "detect $file format" "$fmt" "$want_fmt"
    assert_eq "detect $file backend" "$backend" "$want_backend"
}

check_fmt "game.elf"         "linux-elf"      "native"
check_fmt "game.AppImage"    "linux-appimage" "native-appimage"
check_fmt "game.exe"         "windows-pe"     "wine-proton"
check_fmt "setup.msi"        "windows-msi"    "wine-msiexec"
check_fmt "game.apk"         "android-apk"    "waydroid"
check_fmt "homebrew_ps3.pkg" "ps3-pkg"        "rpcs3"
check_fmt "homebrew_ps4.pkg" "ps4-pkg"        "shadps4"
check_fmt "macos_app.pkg"    "macos-pkg"      "unsupported (macOS XAR/Metal)"
check_fmt "ios_app.ipa"      "ios-ipa"        "unsupported (iOS Darwin/Metal/FairPlay)"
check_fmt "homebrew.nes"     "retro-nes"      "retroarch-libretro"
check_fmt "homebrew.z64"     "retro-n64"      "retroarch-libretro"
check_fmt "homebrew.gba"     "retro-gba"      "retroarch-libretro"

echo
echo "=== 2. Sandboxed Dispatch Dry-Run Tests ==="
dry_ps3="$("$RUNNER" --dry-run "$TMPDIR/fixtures/homebrew_ps3.pkg")"
assert_contains "PS3 .pkg dispatches via orion-sandbox + rpcs3" "$dry_ps3" "orion-sandbox"
assert_contains "PS3 .pkg invokes rpcs3" "$dry_ps3" "rpcs3"

dry_ps4="$("$RUNNER" --dry-run "$TMPDIR/fixtures/homebrew_ps4.pkg")"
assert_contains "PS4 .pkg dispatches via orion-sandbox + shadps4" "$dry_ps4" "orion-sandbox"
assert_contains "PS4 .pkg invokes shadps4" "$dry_ps4" "shadps4"

dry_exe="$("$RUNNER" --dry-run "$TMPDIR/fixtures/game.exe")"
assert_contains "Windows .exe dispatches via orion-sandbox" "$dry_exe" "orion-sandbox"

dry_apk="$("$RUNNER" --dry-run "$TMPDIR/fixtures/game.apk")"
assert_contains "Android .apk dispatches via waydroid" "$dry_apk" "waydroid app install"

dry_nes="$("$RUNNER" --dry-run "$TMPDIR/fixtures/homebrew.nes")"
assert_contains "NES homebrew dispatches via orion-sandbox + retroarch" "$dry_nes" "orion-sandbox"
assert_contains "NES homebrew uses nestopia core" "$dry_nes" "retroarch -L /usr/lib/x86_64-linux-gnu/libretro/nestopia_libretro.so"

dry_custom="$("$RUNNER" --dry-run --core /opt/cores/custom_libretro.so "$TMPDIR/fixtures/homebrew.gba")"
assert_contains "Retro --core override works" "$dry_custom" "retroarch -L /opt/cores/custom_libretro.so"

echo
echo "=== 3. Live orion-sandbox Enforcement (Landlock + Trust Levels) ==="
mkdir -p "$TMPDIR/game" "$TMPDIR/save" "$TMPDIR/secret"
echo "GAME_ASSET_OK" > "$TMPDIR/game/asset.txt"
echo "TOP_SECRET"    > "$TMPDIR/secret/private.txt"

# 3a. Reading game dir succeeds
out="$("$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- /bin/cat "$TMPDIR/game/asset.txt")"
assert_eq "sandbox allows reading game-dir" "$out" "GAME_ASSET_OK"

# 3b. Writing save dir succeeds
"$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- /bin/sh -c "echo SAVE_OK > '$TMPDIR/save/slot1.sav'"
assert_eq "sandbox allows writing save-dir" "$(cat "$TMPDIR/save/slot1.sav")" "SAVE_OK"

# 3c. Writing to read-only game dir MUST fail
if "$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- /bin/sh -c "echo HACK > '$TMPDIR/game/hacked.txt'" 2>/dev/null; then
    echo "  [FAIL] sandbox allowed writing to read-only game-dir!"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] sandbox blocked writing to read-only game-dir"
    PASS=$((PASS + 1))
fi

# 3d. Reading unauthorized secret dir MUST fail
if "$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- /bin/cat "$TMPDIR/secret/private.txt" >/dev/null 2>&1; then
    echo "  [FAIL] sandbox allowed reading unauthorized directory!"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] sandbox blocked reading unauthorized directory"
    PASS=$((PASS + 1))
fi

# 3e. Untrusted trust level displays warning (and fails closed if netns unavailable)
warn_out="$(ORION_ALLOW_DEGRADED_NETNS=1 "$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" --trust untrusted -- /bin/true 2>&1)"
assert_contains "untrusted binary displays security warning" "$warn_out" "WARNING: Running UNTRUSTED binary"

# 3e-2. Narrow XDG_RUNTIME_DIR: D-Bus socket 'bus' MUST be blocked by Landlock
mkdir -p "$TMPDIR/fake-xdg"
echo "DBUS_SECRET" > "$TMPDIR/fake-xdg/bus"
if XDG_RUNTIME_DIR="$TMPDIR/fake-xdg" "$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- /bin/cat "$TMPDIR/fake-xdg/bus" >/dev/null 2>&1; then
    echo "  [FAIL] sandbox allowed reading XDG_RUNTIME_DIR/bus (D-Bus escape vector)!"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] sandbox blocked XDG_RUNTIME_DIR/bus (narrow socket policy)"
    PASS=$((PASS + 1))
fi

# 3f. seccomp-bpf blocks high-risk syscalls on BOTH x86_64 AND i386 (int 0x80) with EPERM
cat > "$TMPDIR/game/seccomp_probe.c" <<'EOF'
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(void) {
    errno = 0;
    long r1 = ptrace(PTRACE_TRACEME, 0, NULL, NULL);
    int e1 = errno;
    errno = 0;
    long r2 = syscall(__NR_bpf, 0, NULL, 0);
    int e2 = errno;
    long r3 = 0;
    /* Attempt 32-bit int 0x80 ptrace (i386 nr 26) to verify no i386 bypass */
    __asm__ volatile ("int $0x80" : "=a"(r3) : "a"(26), "b"(0), "c"(0), "d"(0), "S"(0) : "memory");
    if (r1 == -1 && e1 == EPERM && r2 == -1 && e2 == EPERM && r3 == -EPERM) {
        puts("SECCOMP_BPF_BLOCKED_OK");
        return 0;
    }
    printf("FAIL r1=%ld e1=%d r2=%ld e2=%d r3=%ld\n", r1, e1, r2, e2, r3);
    return 1;
}
EOF
gcc -O2 -o "$TMPDIR/game/seccomp_probe" "$TMPDIR/game/seccomp_probe.c"
sc_out="$("$SANDBOX" --game-dir "$TMPDIR/game" --save-dir "$TMPDIR/save" -- "$TMPDIR/game/seccomp_probe")"
assert_eq "seccomp-bpf blocks x86_64 ptrace/bpf AND i386 int 0x80 ptrace with EPERM" "$sc_out" "SECCOMP_BPF_BLOCKED_OK"

# 3f-2. Quarantine Workspace redirects $HOME and isolates between two workspaces
mkdir -p "$TMPDIR/ws1" "$TMPDIR/ws2/home"
echo "OTHER_GAME_SECRET" > "$TMPDIR/ws2/home/secret.txt"
ws_home="$(ORION_ALLOW_DEGRADED_NETNS=1 "$SANDBOX" --game-dir "$TMPDIR/game" --workspace "$TMPDIR/ws1" --trust consented-quarantine -- /bin/sh -c 'echo "$HOME"' 2>/dev/null)"
assert_eq "workspace redirects HOME to isolated ws/home" "$ws_home" "$TMPDIR/ws1/home"

if ORION_ALLOW_DEGRADED_NETNS=1 "$SANDBOX" --game-dir "$TMPDIR/game" --workspace "$TMPDIR/ws1" --trust consented-quarantine -- /bin/cat "$TMPDIR/ws2/home/secret.txt" >/dev/null 2>&1; then
    echo "  [FAIL] workspace 1 was able to read workspace 2!"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] workspace 1 blocked from reading workspace 2"
    PASS=$((PASS + 1))
fi

echo
echo "=== 4. Live Native ELF Execution Through orion-run ==="
cat > "$TMPDIR/game/hello.c" <<'EOF'
#include <stdio.h>
int main(void) { puts("ORION_NATIVE_ELF_OK"); return 0; }
EOF
gcc -O2 -o "$TMPDIR/game/hello_game" "$TMPDIR/game/hello.c"
elf_out="$("$RUNNER" --save-dir "$TMPDIR/save" "$TMPDIR/game/hello_game")"
assert_eq "orion-run executes native ELF inside sandbox" "$elf_out" "ORION_NATIVE_ELF_OK"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
