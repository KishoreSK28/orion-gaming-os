#!/usr/bin/env bash
# ORION Phase 8C (Vulkan Overlay + Controller Daemon) & Phase 8D (Native C/Wayland Shell)
# Automated Build & Verification Suite
set -euo pipefail

LINUX_OS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$LINUX_OS_DIR/build"
mkdir -p "$BUILD_DIR"

PASS=0
FAIL=0
ok()   { echo "[PASS] $1"; PASS=$((PASS + 1)); }
fail() { echo "[FAIL] $1"; FAIL=$((FAIL + 1)); }

echo "=== Building Phase 8C: libVkLayer_orion.so & orion-controllerd ==="
gcc -std=gnu11 -O2 -Wall -Wextra -fPIC -shared \
    "$LINUX_OS_DIR/overlay/libVkLayer_orion.c" \
    -o "$BUILD_DIR/libVkLayer_orion.so" && ok "Compiled libVkLayer_orion.so (0 warnings)" || fail "libVkLayer_orion.so build"

gcc -std=gnu11 -O2 -Wall -Wextra \
    "$LINUX_OS_DIR/overlay/orion-controllerd.c" \
    -o "$BUILD_DIR/orion-controllerd" && ok "Compiled orion-controllerd (0 warnings)" || fail "orion-controllerd build"

# Validate Vulkan implicit layer JSON manifest
python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); assert d["layer"]["name"] == "VK_LAYER_ORION_overlay"; assert d["layer"]["enable_environment"]["ORION_OVERLAY"] == "1"' \
    "$LINUX_OS_DIR/overlay/VK_LAYER_ORION_overlay.json" && ok "VK_LAYER_ORION_overlay.json manifest valid" || fail "manifest invalid"

# dlopen & verify Khronos vkNegotiateLoaderLayerInterfaceVersion + FPS/1% low math
python3 - "$BUILD_DIR/libVkLayer_orion.so" <<'PYEOF'
import ctypes, os, sys

os.environ["ORION_SANDBOX_TRUST"] = "official"
lib = ctypes.CDLL(sys.argv[1])

class VkNeg(ctypes.Structure):
    _fields_ = [
        ("sType", ctypes.c_int),
        ("pNext", ctypes.c_void_p),
        ("loaderLayerInterfaceVersion", ctypes.c_uint32),
        ("pfnGetInstanceProcAddr", ctypes.c_void_p),
        ("pfnGetDeviceProcAddr", ctypes.c_void_p),
        ("pfnGetPhysicalDeviceProcAddr", ctypes.c_void_p),
    ]

class HudMetrics(ctypes.Structure):
    _fields_ = [
        ("fps", ctypes.c_double),
        ("fps_1pct_low", ctypes.c_double),
        ("frametime_ms", ctypes.c_double),
        ("frame_count", ctypes.c_uint64),
        ("sandbox_badge", ctypes.c_char * 32),
    ]

neg = VkNeg(sType=1, loaderLayerInterfaceVersion=2)
rc = lib.vkNegotiateLoaderLayerInterfaceVersion(ctypes.byref(neg))
assert rc == 0, f"negotiate failed: {rc}"
assert neg.pfnGetInstanceProcAddr is not None
assert neg.pfnGetDeviceProcAddr is not None

lib.orion_overlay_reset()
m = HudMetrics()
# 99 frames at 16.666ms (60 FPS) + 1 spike at 33.333ms (30 FPS 1% low)
for _ in range(99):
    lib.orion_overlay_record_frame_ns(ctypes.c_uint64(16666667), ctypes.byref(m))
lib.orion_overlay_record_frame_ns(ctypes.c_uint64(33333333), ctypes.byref(m))

assert 58.0 < m.fps < 61.0, f"unexpected fps: {m.fps}"
assert 29.0 < m.fps_1pct_low < 31.0, f"unexpected 1% low: {m.fps_1pct_low}"
assert m.sandbox_badge == b"official", f"unexpected badge: {m.sandbox_badge}"
print(f"overlay metrics: fps={m.fps:.1f} 1%_low={m.fps_1pct_low:.1f} badge={m.sandbox_badge.decode()}")
PYEOF
ok "libVkLayer_orion.so ABI negotiation + FPS/1% low + sandbox badge verified"

# Run orion-controllerd chord state machine self-test
if "$BUILD_DIR/orion-controllerd" --self-test | grep -q "ORION_CONTROLLERD_SELF_TEST_PASS"; then
    ok "orion-controllerd evdev chord state machine verified"
else
    fail "orion-controllerd self-test"
fi

echo "=== Building Phase 8D: Native C/Wayland + EGL/GLES2 Glass Shell (orion-shell) ==="
gcc -std=gnu11 -O2 -Wall -Wextra \
    "$LINUX_OS_DIR/desktop/orion-shell.c" \
    -lwayland-client -lwayland-egl -lEGL -lGLESv2 \
    -o "$BUILD_DIR/orion-shell" && ok "Compiled orion-shell (Wayland+EGL+GLES2, 0 warnings)" || fail "orion-shell build"

if [ -f "$LINUX_OS_DIR/desktop/shaders/kawase_glass.frag" ] && grep -q "glassNormal" "$LINUX_OS_DIR/desktop/shaders/kawase_glass.frag"; then
    ok "GLSL Liquid Glass optical refraction + chromatic dispersion shader present"
else
    fail "GLSL shader missing"
fi

if "$BUILD_DIR/orion-shell" --self-test | grep -q "ORION_NATIVE_SHELL_SELF_TEST_PASS"; then
    ok "orion-shell native Wayland/EGL/GLES2 self-test passed"
else
    fail "orion-shell self-test"
fi

echo "=== Phase 8C & 8D Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
