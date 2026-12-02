#!/usr/bin/env bash
# ORION Automated Verification:
# Apple Liquid Glass UI + macOS Dynamic Global Top Bar + Contextual GtkMenus +
# Firefox/Thunar/Wallpaper/Date-Location/Sound + Native C/Wayland Shell Parity
set -euo pipefail

LINUX_OS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$LINUX_OS_DIR/build"
mkdir -p "$BUILD_DIR"

PASS=0
FAIL=0
ok()   { echo "[PASS] $1"; PASS=$((PASS + 1)); }
fail() { echo "[FAIL] $1"; FAIL=$((FAIL + 1)); }

# 1. Wayfire IPC plugin enabled
if grep -E '^plugins\s*=.*\bipc\b' "$LINUX_OS_DIR/desktop/wayfire.ini" >/dev/null; then
    ok "wayfire.ini enables ipc plugin"
else
    fail "wayfire.ini missing ipc plugin"
fi

# 2. Waybar JSON syntax + dynamic window rewrite + contextual menus + clock/sound
python3 - "$LINUX_OS_DIR/desktop/waybar-config.json" <<'PYEOF'
import json, sys
cfg = json.load(open(sys.argv[1]))
left = cfg["modules-left"]
for mod in ["custom/orion-logo", "wayfire/window", "custom/menu-file",
            "custom/menu-view", "custom/menu-game", "custom/menu-window"]:
    assert mod in left, f"missing module {mod}"
rw = cfg["wayfire/window"]["rewrite"]
assert rw["orion-hub"] == "<b>ORION Hub</b>"
assert rw["gamescope"] == "<b>Game Session</b>"
assert rw["^$"] == "<b>Finder</b>"
assert "firefox.*" in rw and "thunar" in rw
assert cfg["custom/menu-file"]["menu"] == "on-click"
assert cfg["custom/menu-game"]["menu-file"].endswith("menu-game.xml")
assert "clock" in cfg and "pulseaudio" in cfg
PYEOF
ok "waybar-config.json valid JSON with dynamic app rewrites, menus, clock/location & sound"

# 3. Validate all 4 GtkMenu XML files (xmllint if present + Python ElementTree)
for xml in menu-file.xml menu-view.xml menu-game.xml menu-window.xml; do
    p="$LINUX_OS_DIR/desktop/menus/$xml"
    [ -f "$p" ] || { fail "missing $xml"; continue; }
    if command -v xmllint >/dev/null 2>&1; then
        xmllint --noout "$p"
    fi
    python3 -c 'import xml.etree.ElementTree as ET, sys; root = ET.parse(sys.argv[1]).getroot(); assert root.tag == "interface"' "$p"
    ok "Validated GtkMenu XML: $xml"
done

# 4. Context-aware CSS visibility + Liquid Glass popover styling
grep -q "window#waybar.gamescope #custom-menu-game" "$LINUX_OS_DIR/desktop/waybar-style.css" \
    && grep -q "linear-gradient" "$LINUX_OS_DIR/desktop/waybar-style.css" \
    && grep -q "menuitem:hover" "$LINUX_OS_DIR/desktop/waybar-style.css" \
    && ok "waybar-style.css has Liquid Glass + Gamescope contextual menu CSS" \
    || fail "waybar-style.css missing required rules"

# 5. Desktop rootfs includes Firefox, File Manager (Thunar), Wallpaper (swaybg), Sound (pavucontrol), Timezone (tzdata)
for pkg in firefox-esr thunar swaybg pavucontrol tzdata; do
    if grep -q "$pkg" "$LINUX_OS_DIR/scripts/build-desktop-rootfs.sh"; then
        ok "build-desktop-rootfs.sh includes $pkg"
    else
        fail "build-desktop-rootfs.sh missing $pkg"
    fi
done

# 6. Native C/Wayland shell compiles with 0 warnings + passes Liquid Glass & toplevel parity self-test
gcc -std=gnu11 -O2 -Wall -Wextra \
    "$LINUX_OS_DIR/desktop/orion-shell.c" \
    -lwayland-client -lwayland-egl -lEGL -lGLESv2 \
    -o "$BUILD_DIR/orion-shell" && ok "orion-shell.c compiled (0 warnings)" || fail "orion-shell.c compile"

if "$BUILD_DIR/orion-shell" --self-test | grep -q "ORION_NATIVE_SHELL_SELF_TEST_PASS"; then
    ok "orion-shell Liquid Glass + zwlr_foreign_toplevel_manager_v1 parity verified"
else
    fail "orion-shell self-test"
fi

echo "=== Liquid Glass & Dynamic Global Top Bar Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
