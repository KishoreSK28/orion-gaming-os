#!/usr/bin/env bash
#
# orion-hw-test.sh — Full Hardware, Connectivity, Multimedia & Desktop Self-Test
#
# Run on your host or inside bare-metal ORION OS (USB/NVMe boot) to verify:
#   - Storage (NVMe, SATA SSD/HDD, USB, SD card, file copy/cut/undo/redo)
#   - Clipboard (Wayland wl-copy/wl-paste or X11 xclip/xsel copy & paste)
#   - Network (Ethernet, Wi-Fi, DNS & Internet reachability)
#   - Bluetooth (adapter & BlueZ daemon)
#   - GPU & Multi-Monitor (NVIDIA/AMD/Intel, Vulkan, DRM, connected displays)
#   - Audio, Webcam & Multimedia (PipeWire, ALSA, FFmpeg, MPV, /dev/video*)
#   - Input & Gamepads (keyboard, mouse, Xbox/PlayStation/generic controllers)
#   - ORION Core (orion-sandbox, orion-run, CPU governor, vm.max_map_count)
#

set -uo pipefail

PASS=0
WARN=0
FAIL=0

ok()   { echo "  [PASS] $*"; PASS=$((PASS + 1)); }
warn() { echo "  [WARN] $*"; WARN=$((WARN + 1)); }
fail() { echo "  [FAIL] $*"; FAIL=$((FAIL + 1)); }

echo "============================================================"
echo "  ORION Gaming OS — Complete Hardware & Desktop Audit"
echo "============================================================"
echo "Kernel: $(uname -r) ($(uname -m)) | Host: $(hostname)"
echo

echo "[1/8] Storage (NVMe, SSD/HDD, USB, SD Card) & File Copy/Cut/Undo"
if command -v lsblk >/dev/null 2>&1; then
    DISKS="$(lsblk -d -o NAME,TRAN,SIZE,MODEL --noheadings 2>/dev/null | sed '/^loop/d')"
    if [ -n "$DISKS" ]; then
        ok "Block devices detected:"
        echo "$DISKS" | sed 's/^/         /'
    else
        warn "No physical block devices reported by lsblk"
    fi
fi
[ -e /dev/nvme0n1 ] && ok "NVMe drive present (/dev/nvme0n1)" || warn "No /dev/nvme0n1 visible (sandbox or non-NVMe host)"
ls /dev/mmcblk* >/dev/null 2>&1 && ok "SD/MMC card detected" || echo "  [INFO] No SD card currently inserted"

# File copy, cut (move), and undo/redo round-trip test in temp dir
TMP_FS="$(mktemp -d)"
echo "ORION_FILE_OP_TEST" > "$TMP_FS/orig.txt"
cp "$TMP_FS/orig.txt" "$TMP_FS/copy.txt"
mv "$TMP_FS/copy.txt" "$TMP_FS/cut.txt"
# Undo cut -> move back; Redo cut -> move forward
mv "$TMP_FS/cut.txt" "$TMP_FS/copy.txt"
mv "$TMP_FS/copy.txt" "$TMP_FS/cut.txt"
if [ -f "$TMP_FS/cut.txt" ] && [ "$(cat "$TMP_FS/cut.txt")" = "ORION_FILE_OP_TEST" ]; then
    ok "File operations (copy / cut / undo / redo) verified"
else
    fail "File operations test failed"
fi
rm -rf "$TMP_FS"

echo
echo "[2/8] Desktop Clipboard (Copy & Paste)"
CLIP_STR="ORION_CLIPBOARD_OK_$$"
if [ -n "${WAYLAND_DISPLAY:-}" ] && command -v wl-copy >/dev/null 2>&1 && command -v wl-paste >/dev/null 2>&1; then
    printf '%s' "$CLIP_STR" | wl-copy 2>/dev/null || true
    GOT="$(wl-paste -n 2>/dev/null || true)"
    [ "$GOT" = "$CLIP_STR" ] && ok "Wayland clipboard copy/paste verified (wl-clipboard)" || warn "Wayland clipboard unavailable in current session"
elif [ -n "${DISPLAY:-}" ] && command -v xclip >/dev/null 2>&1; then
    printf '%s' "$CLIP_STR" | xclip -selection clipboard 2>/dev/null || true
    GOT="$(xclip -o -selection clipboard 2>/dev/null || true)"
    [ "$GOT" = "$CLIP_STR" ] && ok "X11 clipboard copy/paste verified (xclip)" || warn "X11 clipboard unavailable in current session"
else
    warn "No active graphical clipboard tool (wl-copy/xclip) in this terminal"
fi

echo
echo "[3/8] Network (Ethernet, Wi-Fi & Internet)"
if command -v nmcli >/dev/null 2>&1; then
    NM_DEVS="$(nmcli -t -f DEVICE,TYPE,STATE,CONNECTION dev 2>/dev/null | grep -E ':(ethernet|wifi):' || true)"
    if [ -n "$NM_DEVS" ]; then
        ok "NetworkManager interfaces:"
        echo "$NM_DEVS" | sed 's/^/         /'
    else
        warn "NetworkManager reported no ethernet/wifi interfaces"
    fi
else
    IFACES="$(ls /sys/class/net 2>/dev/null | grep -v '^lo$' | tr '\n' ' ')"
    [ -n "$IFACES" ] && ok "Kernel network interfaces: $IFACES" || warn "No network interfaces found"
fi
if ping -c 1 -W 2 1.1.1.1 >/dev/null 2>&1; then
    ok "Internet IPv4 connectivity (ping 1.1.1.1)"
else
    warn "No Internet ping (offline, firewall, or sandboxed environment)"
fi
if getent hosts deb.debian.org >/dev/null 2>&1; then
    ok "DNS resolution active (deb.debian.org)"
else
    warn "DNS lookup unavailable (offline or sandboxed)"
fi

echo
echo "[4/8] Bluetooth"
if command -v bluetoothctl >/dev/null 2>&1; then
    BT_SHOW="$(bluetoothctl show 2>/dev/null || true)"
    if echo "$BT_SHOW" | grep -q "Controller "; then
        BT_PWR="$(echo "$BT_SHOW" | awk '/Powered:/{print $2; exit}')"
        ok "Bluetooth controller detected (Powered: ${BT_PWR:-unknown})"
    else
        warn "bluetoothctl present but no active controller (start bluetooth.service or check rfkill)"
    fi
else
    warn "bluetoothctl not installed"
fi

echo
echo "[5/8] GPU, Vulkan & Multi-Monitor Displays"
if command -v nvidia-smi >/dev/null 2>&1 && nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader >/dev/null 2>&1; then
    ok "NVIDIA GPU active: $(nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader | head -n1)"
else
    warn "nvidia-smi unavailable in this environment (check on bare-metal host)"
fi
[ -e /dev/dri/renderD128 ] && ok "DRM render node: /dev/dri/renderD128" || warn "No /dev/dri/renderD128"
if command -v vulkaninfo >/dev/null 2>&1; then
    VK_DEVS="$(vulkaninfo --summary 2>/dev/null | grep 'deviceName' | sed 's/^[[:space:]]*//' | tr '\n' '; ' || true)"
    [ -n "$VK_DEVS" ] && ok "Vulkan devices: $VK_DEVS" || warn "vulkaninfo returned no devices"
fi
CONN_DISP="$(for s in /sys/class/drm/card*-*/status; do [ -f "$s" ] && [ "$(cat "$s")" = "connected" ] && basename "$(dirname "$s")"; done | tr '\n' ' ')"
[ -n "$CONN_DISP" ] && ok "Connected displays: $CONN_DISP" || warn "No connected DRM displays reported"

echo
echo "[6/8] Audio, Webcam & Multimedia"
command -v pipewire >/dev/null 2>&1 && ok "PipeWire audio server installed" || warn "PipeWire not installed"
if command -v wpctl >/dev/null 2>&1; then
    VOL="$(wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null || true)"
    [ -n "$VOL" ] && ok "PipeWire sink: $VOL" || warn "No active PipeWire sink in this session"
fi
if command -v aplay >/dev/null 2>&1 && aplay -l 2>/dev/null | grep -q '^card '; then
    ok "ALSA audio cards: $(aplay -l 2>/dev/null | grep '^card ' | wc -l) detected"
else
    warn "No ALSA playback cards visible in this session"
fi
ls /dev/video* >/dev/null 2>&1 && ok "Webcam detected ($(ls /dev/video* | tr '\n' ' '))" || echo "  [INFO] No /dev/video* webcam visible"
for mm in ffmpeg mpv gst-launch-1.0; do
    command -v "$mm" >/dev/null 2>&1 && ok "Multimedia tool ready: $mm" || echo "  [INFO] Optional multimedia tool not installed on host: $mm"
done

echo
echo "[7/8] Input & Game Controllers"
JS="$(ls /dev/input/js* 2>/dev/null | tr '\n' ' ' || true)"
[ -n "$JS" ] && ok "Game controllers detected: $JS" || echo "  [INFO] No /dev/input/js* gamepad visible in this session"
ls /dev/input/event* >/dev/null 2>&1 && ok "Input evdev devices: $(ls /dev/input/event* 2>/dev/null | wc -l)" || echo "  [INFO] /dev/input/event* not exposed in sandbox"

echo
echo "[8/8] ORION Gaming & Security Stack"
GOV="$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo unknown)"
MAP="$(cat /proc/sys/vm/max_map_count 2>/dev/null || echo 0)"
echo "  [INFO] CPU Governor: $GOV | vm.max_map_count: $MAP"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
[ -x "$OS_DIR/build/orion-sandbox" ] || [ -x /usr/bin/orion-sandbox ] && ok "orion-sandbox ready" || fail "orion-sandbox missing"
[ -x "$OS_DIR/build/orion-run" ]     || [ -x /usr/bin/orion-run ]     && ok "orion-run ready"     || fail "orion-run missing"

echo
echo "============================================================"
echo "  Summary: $PASS passed, $WARN warnings, $FAIL failed"
echo "============================================================"
[ "$FAIL" -eq 0 ]
