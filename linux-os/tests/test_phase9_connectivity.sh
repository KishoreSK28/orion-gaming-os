#!/usr/bin/env bash
#
# test_phase9_connectivity.sh — Automated tests for Phase 9 Bare-Metal Network,
#                               Wi-Fi, Ethernet, Bluetooth, Audio & Multimedia
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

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

echo "=== Phase 9 — Bare-Metal Connectivity, Audio & Multimedia Tests ==="

kfrag="$(cat "$OS_DIR/config/orion-gaming.fragment")"
assert_contains "kernel enables Intel VMD (NVMe)"        "$kfrag" "CONFIG_VMD=y"
assert_contains "kernel enables SATA AHCI (SSD/HDD)"     "$kfrag" "CONFIG_SATA_AHCI=y"
assert_contains "kernel enables USB Storage boot"        "$kfrag" "CONFIG_USB_STORAGE=y"
assert_contains "kernel enables USB UAS"                 "$kfrag" "CONFIG_USB_UAS=y"
assert_contains "kernel enables SD/MMC card readers"     "$kfrag" "CONFIG_MMC_SDHCI_PCI=y"
assert_contains "kernel enables exFAT (USB/SD cards)"    "$kfrag" "CONFIG_EXFAT_FS=y"
assert_contains "kernel enables NTFS3 (Windows drives)"  "$kfrag" "CONFIG_NTFS3_FS=y"
assert_contains "kernel enables Btrfs"                   "$kfrag" "CONFIG_BTRFS_FS=y"
assert_contains "kernel enables Realtek r8169 Ethernet"  "$kfrag" "CONFIG_R8169=m"
assert_contains "kernel enables MediaTek MT7921 Wi-Fi"   "$kfrag" "CONFIG_MT7921E=m"
assert_contains "kernel enables Intel iwlwifi"           "$kfrag" "CONFIG_IWLWIFI=m"
assert_contains "kernel enables Bluetooth USB"           "$kfrag" "CONFIG_BT_HCIBTUSB=m"
assert_contains "kernel enables Bluetooth HID gamepads"  "$kfrag" "CONFIG_BT_HIDP=m"
assert_contains "kernel enables Intel HDA + HDMI Audio"  "$kfrag" "CONFIG_SND_HDA_CODEC_HDMI=m"
assert_contains "kernel enables Intel SOF DSP Audio"     "$kfrag" "CONFIG_SND_SOC_SOF_PCI=m"
assert_contains "kernel enables UVC Webcam video"        "$kfrag" "CONFIG_USB_VIDEO_CLASS=m"

plan="$("$OS_DIR/scripts/build-desktop-rootfs.sh" --dry-run)"
assert_contains "rootfs includes udisks2 + exFAT/NTFS/Btrfs/NVMe" "$plan" "udisks2,exfatprogs,ntfs-3g,btrfs-progs,dosfstools,e2fsprogs,nvme-cli"
assert_contains "rootfs includes NetworkManager + wpasupplicant" "$plan" "network-manager,wpasupplicant"
assert_contains "rootfs includes BlueZ Bluetooth"                "$plan" "bluez,bluez-tools"
assert_contains "rootfs includes PipeWire + ALSA"                "$plan" "pipewire,pipewire-pulse,pipewire-alsa,wireplumber,alsa-utils"
assert_contains "rootfs includes MediaTek/Realtek/Intel/SOF fw"  "$plan" "firmware-realtek,firmware-iwlwifi,firmware-mediatek,firmware-sof-signed"
assert_contains "rootfs includes GStreamer + FFmpeg + MPV"       "$plan" "gstreamer1.0-libav,ffmpeg,mpv"
assert_contains "rootfs includes Mesa VA-API hardware video"     "$plan" "mesa-va-drivers"
assert_contains "rootfs includes wlr-randr + kanshi multi-mon" "$plan" "wlr-randr,kanshi"

wf="$(cat "$OS_DIR/desktop/wayfire.ini")"
assert_contains "Wayfire enables VRR + multi-monitor outputs"  "$wf" "vrr = true"
assert_contains "Wayfire autostarts kanshi hotplug daemon"     "$wf" "kanshi = /usr/bin/kanshi"

# Live Control Center API test
TMPDIR="$(mktemp -d)"
trap 'kill "${SRV_PID:-}" 2>/dev/null || true; rm -rf "$TMPDIR"' EXIT
PORT=17779
python3 "$OS_DIR/hub/orion-hub.py" --db "$TMPDIR/lib.json" serve --host 127.0.0.1 --port "$PORT" >/dev/null 2>&1 &
SRV_PID=$!

for _ in $(seq 1 30); do
    if python3 -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:$PORT/api/connectivity', timeout=0.5)" >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done

conn="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/api/connectivity').read().decode())")"
assert_contains "Control Center /api/connectivity reports interfaces" "$conn" '"interfaces":'
assert_contains "Control Center /api/connectivity reports bluetooth"  "$conn" '"bluetooth":'
assert_contains "Control Center /api/connectivity reports audio"      "$conn" '"audio":'
assert_contains "Control Center /api/connectivity reports multimedia" "$conn" '"multimedia":'

disp="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/api/displays').read().decode())")"
assert_contains "Control Center /api/displays reports monitors" "$disp" '"displays":'

bt_no_csrf="$(python3 -c "import urllib.request, urllib.error
try:
    req = urllib.request.Request('http://127.0.0.1:$PORT/api/connectivity/bluetooth', data=b'{\"power\":\"on\"}', headers={'Content-Type':'application/json'})
    urllib.request.urlopen(req); print(200)
except urllib.error.HTTPError as e: print(e.code)")"
assert_contains "Control Center POST without CSRF rejected (403)" "$bt_no_csrf" "403"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
