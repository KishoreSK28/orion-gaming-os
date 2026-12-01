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
export ORION_HUB_WORKSPACES="$TMPDIR/workspaces"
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

# Extract session CSRF token from HTML
CSRF_TOKEN="$(echo "$html" | grep -oE 'ORION_TOKEN = "[0-9a-f]+"' | head -n1 | cut -d'"' -f2)"

# POST without CSRF token MUST fail with 403
no_tok_code="$(python3 -c "import json, urllib.request, urllib.error
try:
    req = urllib.request.Request('http://127.0.0.1:$PORT/api/setup/complete', data=b'{}', headers={'Content-Type':'application/json'})
    urllib.request.urlopen(req)
    print(200)
except urllib.error.HTTPError as e:
    print(e.code)")"
assert_contains "POST without CSRF token rejected (403)" "$no_tok_code" "403"

# POST with evil cross-origin MUST fail with 403
evil_code="$(python3 -c "import json, urllib.request, urllib.error
try:
    req = urllib.request.Request('http://127.0.0.1:$PORT/api/setup/complete', data=b'{}', headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN','Origin':'https://evil.example'})
    urllib.request.urlopen(req)
    print(200)
except urllib.error.HTTPError as e:
    print(e.code)")"
assert_contains "POST from non-localhost Origin rejected (403)" "$evil_code" "403"

setup_done="$(python3 -c "import json, urllib.request; req = urllib.request.Request('http://127.0.0.1:$PORT/api/setup/complete', data=json.dumps({'username':'kishore','hostname':'orion-pc','glass_style':'deep','accent':'#a78bfa','runtimes':['linux-elf','windows-pe']}).encode(), headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN'}); print(urllib.request.urlopen(req).read().decode())")"
assert_contains "OOBE /api/setup/complete marks setup done" "$setup_done" '"completed": true'
assert_contains "OOBE persists custom username" "$setup_done" '"username": "kishore"'

# 5. Quarantine Workspace Consent, Wipe & SHA-256 Tamper Detection
export ORION_HUB_WORKSPACES="$TMPDIR/workspaces"
printf '\x7fELF\x02\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00' > "$TMPDIR/unverified.elf"
add_u="$(python3 "$OS_DIR/hub/orion-hub.py" --db "$DB" add "$TMPDIR/unverified.elf" --name "Unverified Test" --trust untrusted)"
UID_G="$(echo "$add_u" | awk '{for(i=1;i<=NF;i++) if($i~/^id=/) {sub(/^id=/,"",$i); print $i}}')"

# 5a. Launch before consent MUST return 403
pre_code="$(python3 -c "import json, urllib.request, urllib.error
try:
    req = urllib.request.Request('http://127.0.0.1:$PORT/api/launch', data=json.dumps({'id':'$UID_G'}).encode(), headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN'})
    urllib.request.urlopen(req); print(200)
except urllib.error.HTTPError as e: print(e.code)")"
assert_contains "Unverified binary blocked before consent (403)" "$pre_code" "403"

# 5b. Grant consent -> provisions Quarantine Workspace + consent.json
c_out="$(python3 -c "import json, urllib.request; req = urllib.request.Request('http://127.0.0.1:$PORT/api/consent', data=json.dumps({'id':'$UID_G'}).encode(), headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN'}); print(urllib.request.urlopen(req).read().decode())")"
assert_contains "Consent transitions game to consented-quarantine" "$c_out" '"trust": "consented-quarantine"'
WS_PATH="$(python3 -c "import json,sys; print(json.loads(sys.argv[1])['workspace'])" "$c_out")"
assert_contains "Workspace consent.json created" "$(cat "$WS_PATH/consent.json")" '"sha256":'

# 5c. Wipe workspace erases dropped files in ws/home
echo "DROPPED_MALWARE" > "$WS_PATH/home/evil.bin"
w_out="$(python3 -c "import json, urllib.request; req = urllib.request.Request('http://127.0.0.1:$PORT/api/workspace/wipe', data=json.dumps({'id':'$UID_G'}).encode(), headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN'}); print(urllib.request.urlopen(req).read().decode())")"
assert_contains "Wipe workspace succeeds" "$w_out" "Wiped Quarantine Workspace"
if [ ! -e "$WS_PATH/home/evil.bin" ]; then
    echo "  [PASS] Wipe workspace eradicated dropped file"
    PASS=$((PASS + 1))
else
    echo "  [FAIL] Dropped file survived workspace wipe!"
    FAIL=$((FAIL + 1))
fi

# 5d. Tampering with binary invalidates SHA-256 consent (409)
printf 'X' >> "$TMPDIR/unverified.elf"
tamper_code="$(python3 -c "import json, urllib.request, urllib.error
try:
    req = urllib.request.Request('http://127.0.0.1:$PORT/api/launch', data=json.dumps({'id':'$UID_G'}).encode(), headers={'Content-Type':'application/json','X-Orion-Token':'$CSRF_TOKEN'})
    urllib.request.urlopen(req); print(200)
except urllib.error.HTTPError as e: print(e.code)")"
assert_contains "Tampered binary revokes consent and blocks launch (409)" "$tamper_code" "409"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
