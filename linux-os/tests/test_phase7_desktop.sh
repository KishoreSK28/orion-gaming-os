#!/usr/bin/env bash
#
# test_phase7_desktop.sh — Automated tests for Phase 7 macOS Glass Desktop & Builder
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

echo "=== Phase 7 — Glass Desktop Shell, Compositor & Builder Tests ==="

# 1. Wayfire & Hyprland glass blur configs
wf="$(cat "$OS_DIR/desktop/wayfire.ini")"
assert_contains "Wayfire enables Kawase glass blur" "$wf" "method = kawase"
assert_contains "Wayfire autostarts orion-session" "$wf" "orion_shell = /usr/bin/orion-session"

hl="$(cat "$OS_DIR/desktop/hyprland.conf")"
assert_contains "Hyprland enables blur" "$hl" "enabled = true"
assert_contains "Hyprland enables rounded corners" "$hl" "rounding = 16"
assert_contains "Hyprland launches orion-session" "$hl" "exec-once = /usr/bin/orion-session"

# 2. Systemd unit & session script syntax
svc="$(cat "$OS_DIR/desktop/orion-shell.service")"
assert_contains "systemd service targets graphical.target" "$svc" "WantedBy=graphical.target"
assert_contains "systemd service runs wayfire" "$svc" "ExecStart=/usr/bin/wayfire"

if bash -n "$OS_DIR/desktop/orion-session.sh" && bash -n "$OS_DIR/scripts/build-desktop-rootfs.sh"; then
    echo "  [PASS] session and desktop rootfs scripts pass bash syntax check"
    PASS=$((PASS + 1))
else
    echo "  [FAIL] bash syntax check failed"
    FAIL=$((FAIL + 1))
fi

# 3. Desktop rootfs builder dry-run plan
plan="$("$OS_DIR/scripts/build-desktop-rootfs.sh" --dry-run)"
assert_contains "desktop builder includes Wayfire glass compositor" "$plan" "wayfire"
assert_contains "desktop builder includes Wine + DXVK" "$plan" "wine,dxvk"
assert_contains "desktop builder includes RetroArch + cores" "$plan" "retroarch"
assert_contains "desktop builder plan succeeds" "$plan" "ORION_DESKTOP_PLAN_OK"

# 4. Live Glass UI HTTP server test
TMPDIR="$(mktemp -d)"
trap 'kill "${SRV_PID:-}" 2>/dev/null || true; rm -rf "$TMPDIR"' EXIT
DB="$TMPDIR/lib.json"
printf '\x7fELF\x02\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00' > "$TMPDIR/demo.elf"
python3 "$OS_DIR/hub/orion-hub.py" --db "$DB" add "$TMPDIR/demo.elf" --name "Glass Demo" >/dev/null

PORT=17777
python3 "$OS_DIR/hub/orion-hub.py" --db "$DB" serve --host 127.0.0.1 --port "$PORT" >/dev/null 2>&1 &
SRV_PID=$!

for _ in $(seq 1 30); do
    if python3 -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:$PORT/api/games', timeout=0.5)" >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done

html="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/').read().decode())")"
assert_contains "Glass UI serves macOS backdrop-filter blur" "$html" "backdrop-filter: blur"
assert_contains "Glass UI serves floating Dock" "$html" "dock-wrap"

api="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/api/games').read().decode())")"
assert_contains "Glass UI /api/games returns added game" "$api" "Glass Demo"

setup_before="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/api/setup').read().decode())")"
assert_contains "First-boot OOBE starts incomplete" "$setup_before" '"completed": false'

sysinfo="$(python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$PORT/api/system-info').read().decode())")"
assert_contains "OOBE /api/system-info reports kernel & runtimes" "$sysinfo" '"linux-elf": true'

setup_done="$(python3 -c "import json, urllib.request; req = urllib.request.Request('http://127.0.0.1:$PORT/api/setup/complete', data=json.dumps({'username':'kishore','hostname':'orion-pc','glass_style':'deep','accent':'#a78bfa','runtimes':['linux-elf','windows-pe']}).encode(), headers={'Content-Type':'application/json'}); print(urllib.request.urlopen(req).read().decode())")"
assert_contains "OOBE /api/setup/complete marks setup done" "$setup_done" '"completed": true'
assert_contains "OOBE persists custom username" "$setup_done" '"username": "kishore"'

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
