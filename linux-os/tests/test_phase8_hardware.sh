#!/usr/bin/env bash
#
# test_phase8_hardware.sh — Automated tests for Phase 8A (Bare-Metal Hardware,
#                           Sysctl, NTSYNC, Firmware) & Phase 8B (Per-Game Shader
#                           Cache & Runtime Version Switcher)
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
RUNNER="$OS_DIR/build/orion-run"
HUB="$OS_DIR/hub/orion-hub.py"

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

PASS=0
FAIL=0

assert_contains() {
    local name="$1" hay="$2" needle="$3"
    if echo "$hay" | grep -qF -- "$needle"; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (missing '$needle')"
        FAIL=$((FAIL + 1))
    fi
}

echo "=== Phase 8A — Bare-Metal Hardware, Sysctl, NTSYNC & Firmware ==="

sysctl_cfg="$(cat "$OS_DIR/config/99-orion-gaming.conf")"
assert_contains "sysctl sets vm.max_map_count = 2147483642" "$sysctl_cfg" "vm.max_map_count = 2147483642"
assert_contains "sysctl tunes split_lock_mitigate = 0" "$sysctl_cfg" "kernel.split_lock_mitigate = 0"

ntsync_rule="$(cat "$OS_DIR/config/60-orion-ntsync.rules")"
assert_contains "udev rule exposes /dev/ntsync to gaming session" "$ntsync_rule" 'KERNEL=="ntsync"'
assert_contains "udev rule grants uaccess tag" "$ntsync_rule" 'TAG+="uaccess"'

kfrag="$(cat "$OS_DIR/config/orion-gaming.fragment")"
assert_contains "kernel fragment enables AMDGPU" "$kfrag" "CONFIG_DRM_AMDGPU=m"
assert_contains "kernel fragment enables Intel Xe" "$kfrag" "CONFIG_DRM_XE=m"
assert_contains "kernel fragment enables Nouveau" "$kfrag" "CONFIG_DRM_NOUVEAU=m"
assert_contains "kernel fragment enables NVMe" "$kfrag" "CONFIG_BLK_DEV_NVME=y"
assert_contains "kernel fragment enables USB xHCI" "$kfrag" "CONFIG_USB_XHCI_HCD=y"

plan="$("$OS_DIR/scripts/build-desktop-rootfs.sh" --dry-run)"
assert_contains "desktop rootfs includes AMD GPU firmware" "$plan" "firmware-amd-graphics"
assert_contains "desktop rootfs includes misc non-free firmware" "$plan" "firmware-misc-nonfree"

# Live hardware probe (informational on headless/sandbox, PASS when present)
if [ -e /dev/dri/renderD128 ]; then
    echo "  [PASS] DRM render node detected (/dev/dri/renderD128)"
    PASS=$((PASS + 1))
else
    echo "  [INFO] /dev/dri/renderD128 not exposed in sandbox (verified in QEMU rootfs test)"
fi

if [ -d /usr/share/vulkan/icd.d ]; then
    hw_icds="$(ls /usr/share/vulkan/icd.d/ | grep -E 'radeon|intel|nouveau|nvidia' | tr '\n' ' ' || true)"
    assert_contains "Hardware Vulkan ICDs present" "$hw_icds" "radeon_icd.json"
fi

echo
echo "=== Phase 8B — Per-Game Shader Cache Isolation & Runtime Switcher ==="

mkdir -p "$TMPDIR/game" "$TMPDIR/save" "$TMPDIR/runtimes/Proton-GE-9-20/bin"
cat > "$TMPDIR/game/env_probe.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
int main(void) {
    printf("MESA=%s\nDXVK=%s\nVKD3D=%s\nGL=%s\n",
           getenv("MESA_SHADER_CACHE_DIR") ? getenv("MESA_SHADER_CACHE_DIR") : "",
           getenv("DXVK_STATE_CACHE_PATH") ? getenv("DXVK_STATE_CACHE_PATH") : "",
           getenv("VKD3D_SHADER_CACHE_PATH") ? getenv("VKD3D_SHADER_CACHE_PATH") : "",
           getenv("__GL_SHADER_DISK_CACHE_PATH") ? getenv("__GL_SHADER_DISK_CACHE_PATH") : "");
    return 0;
}
EOF
gcc -O2 -o "$TMPDIR/game/env_probe" "$TMPDIR/game/env_probe.c"

env_out="$("$RUNNER" --save-dir "$TMPDIR/save" "$TMPDIR/game/env_probe" 2>/dev/null)"
assert_contains "MESA_SHADER_CACHE_DIR isolated in save_dir" "$env_out" "MESA=$TMPDIR/save/shader-cache/mesa"
assert_contains "DXVK_STATE_CACHE_PATH isolated in save_dir" "$env_out" "DXVK=$TMPDIR/save/shader-cache/dxvk"
assert_contains "VKD3D_SHADER_CACHE_PATH isolated in save_dir" "$env_out" "VKD3D=$TMPDIR/save/shader-cache/vkd3d"
assert_contains "__GL_SHADER_DISK_CACHE_PATH isolated in save_dir" "$env_out" "GL=$TMPDIR/save/shader-cache/gl"

# Mock custom Proton-GE runtime
cat > "$TMPDIR/runtimes/Proton-GE-9-20/bin/wine" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod 755 "$TMPDIR/runtimes/Proton-GE-9-20/bin/wine"
printf 'MZ\x90\x00\x03\x00\x00\x00' > "$TMPDIR/game/dx12_title.exe"

export ORION_RUNTIMES_DIR="$TMPDIR/runtimes"
rt_list="$(python3 "$HUB" --db "$TMPDIR/lib.json" runtimes)"
assert_contains "orion-hub runtimes discovers Proton-GE-9-20" "$rt_list" "Proton-GE-9-20"

add_out="$(python3 "$HUB" --db "$TMPDIR/lib.json" add "$TMPDIR/game/dx12_title.exe" --name "DX12 Title")"
GID="$(echo "$add_out" | awk '{for(i=1;i<=NF;i++) if($i~/^id=/) {sub(/^id=/,"",$i); print $i}}')"
perm_out="$(python3 "$HUB" --db "$TMPDIR/lib.json" perms "$GID" --runtime Proton-GE-9-20)"
assert_contains "orion-hub assigns custom runtime per game" "$perm_out" "runtime=Proton-GE-9-20"

dry_rt="$(python3 "$HUB" --db "$TMPDIR/lib.json" launch "$GID" --dry-run)"
assert_contains "orion-run mounts custom runtime read-only in sandbox" "$dry_rt" "--allow-ro $TMPDIR/runtimes/Proton-GE-9-20"
assert_contains "orion-run dispatches selected Proton-GE binary" "$dry_rt" "$TMPDIR/runtimes/Proton-GE-9-20/bin/wine"

echo
echo "=== Anti-Lag Engine — dGPU PRIME Offload & Cgroup Process Cap ==="
assert_contains "orion-run auto-detects discrete GPU offload mode" "$dry_rt" "gpu="

bg_slice="$(cat "$OS_DIR/config/orion-background.slice")"
assert_contains "background cgroup caps CPUQuota=15%" "$bg_slice" "CPUQuota=15%"
assert_contains "background cgroup caps TasksMax=128" "$bg_slice" "TasksMax=128"

game_slice="$(cat "$OS_DIR/config/orion-game.slice")"
assert_contains "game cgroup sets CPUWeight=1000" "$game_slice" "CPUWeight=1000"

gm_out="$("$OS_DIR/tools/orion-gamemode.sh" status)"
assert_contains "orion-gamemode status reports CPU governor" "$gm_out" "CPU Governor:"
assert_contains "orion-gamemode status reports process count" "$gm_out" "Total Processes:"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
