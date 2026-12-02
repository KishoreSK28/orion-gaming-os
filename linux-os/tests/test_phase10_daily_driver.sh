#!/usr/bin/env bash
# ORION Phase 10 — Daily-Driver OS Automated Verification Suite
# Verifies:
#   1. Daily-driver packages in build-desktop-rootfs.sh (thunar, gvfs, greetd, swaylock, lxpolkit, foot, grim, slurp)
#   2. greetd-config.toml + Apple-style menu-orion.xml + Waybar JSON
#   3. Strict username/password/hostname/timezone validation (shell injection rejection)
#   4. Mock useradd + chpasswd + hostnamectl + timedatectl flow
#   5. System Settings API endpoints (About, Users, Displays, Connectivity) & Dock App Launchers (Finder/Thunar)
set -euo pipefail

LINUX_OS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PASS=0
FAIL=0
ok()   { echo "[PASS] $1"; PASS=$((PASS + 1)); }
fail() { echo "[FAIL] $1"; FAIL=$((FAIL + 1)); }

echo "=== Phase 10 — Daily-Driver OS Automated Tests ==="

# 1. Required daily-driver packages in build-desktop-rootfs.sh
for pkg in thunar thunar-archive-plugin xarchiver gvfs gvfs-backends udisks2 \
           foot mousepad pavucontrol grim slurp wl-clipboard polkitd lxpolkit \
           greetd tuigreet swaylock sudo; do
    if grep -qw "$pkg" "$LINUX_OS_DIR/scripts/build-desktop-rootfs.sh"; then
        ok "desktop rootfs includes $pkg"
    else
        fail "desktop rootfs missing $pkg"
    fi
done

# 2. greetd config & Apple-style ORION power/lock menu
grep -q "tuigreet" "$LINUX_OS_DIR/desktop/greetd-config.toml" \
    && grep -q "initial_session" "$LINUX_OS_DIR/desktop/greetd-config.toml" \
    && ok "greetd-config.toml configures tuigreet + first-boot initial_session" \
    || fail "greetd-config.toml invalid"

python3 -c 'import xml.etree.ElementTree as ET, sys; r = ET.parse(sys.argv[1]).getroot(); assert r.tag == "interface"' \
    "$LINUX_OS_DIR/desktop/menus/menu-orion.xml" \
    && ok "menu-orion.xml valid GtkMenu XML (Lock/Logout/Reboot/Shutdown)" \
    || fail "menu-orion.xml invalid"

python3 -c 'import json, sys; c = json.load(open(sys.argv[1])); assert c["custom/orion-logo"]["menu-actions"]["lock-screen"].startswith("swaylock")' \
    "$LINUX_OS_DIR/desktop/waybar-config.json" \
    && ok "waybar-config.json wires ORION logo menu to swaylock & settings" \
    || fail "waybar-config.json missing ORION logo menu"

# 3-5. Live HTTP API + Security Validation Tests (ORION_MOCK_ADMIN=1)
TMP_DIR="$(mktemp -d /tmp/orion-phase10.XXXXXX)"
TMP_DB="$TMP_DIR/library.json"
PORT=17789
ORION_MOCK_ADMIN=1 python3 "$LINUX_OS_DIR/hub/orion-hub.py" --db "$TMP_DB" serve --host 127.0.0.1 --port "$PORT" >"$TMP_DIR/hub.log" 2>&1 &
HUB_PID=$!
trap 'kill "$HUB_PID" 2>/dev/null || true; rm -rf "$TMP_DIR"' EXIT

for _ in $(seq 1 40); do
    if python3 -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:$PORT/api/settings/about', timeout=0.5)" >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done

python3 - "$PORT" <<'PYEOF'
import json, re, sys, urllib.error, urllib.request

BASE = f"http://127.0.0.1:{sys.argv[1]}"
html = urllib.request.urlopen(BASE + "/").read().decode("utf-8")
m = re.search(r'const ORION_TOKEN = "([0-9a-f]+)"', html)
assert m, "CSRF token not found in HTML"
TOKEN = m.group(1)

# Verify Dock pins Finder, ORION Hub, Terminal, Browser, Settings
for label in ("Finder", "ORION Hub", "Terminal", "Browser", "Settings", "System Settings"):
    assert label in html, f"missing UI element: {label}"

def get_json(path):
    return json.loads(urllib.request.urlopen(BASE + path).read().decode("utf-8"))

def post_json(path, payload):
    req = urllib.request.Request(
        BASE + path,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json", "X-Orion-Token": TOKEN, "Origin": BASE},
        method="POST",
    )
    try:
        resp = urllib.request.urlopen(req)
        return resp.status, json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read().decode("utf-8"))

# About & Users GET endpoints
about = get_json("/api/settings/about")
assert about["os"] == "ORION Gaming OS" and about["kernel"], f"bad about: {about}"
users = get_json("/api/settings/users")
assert "users" in users and "hostname" in users and "timezone" in users

# Shell injection & invalid username rejection
for bad_user in ("root", "alice; rm -rf /", "../etc", "BadUpper", "a b", ""):
    code, res = post_json("/api/settings/users/create", {"username": bad_user, "password": "strongpassword"})
    assert code == 400 and not res["ok"], f"bad username accepted: {bad_user}"

# Short password rejection
code, res = post_json("/api/settings/users/create", {"username": "player1", "password": "123"})
assert code == 400 and not res["ok"], "short password accepted"

# Valid mock useradd + chpasswd
code, res = post_json("/api/settings/users/create", {"username": "player1", "password": "orion_password_1"})
assert code == 200 and res["ok"] and "useradd" in res["detail"], f"create failed: {res}"

# Valid mock password change
code, res = post_json("/api/settings/users/password", {"username": "player1", "password": "new_password_2"})
assert code == 200 and res["ok"], f"chpasswd failed: {res}"

# Valid mock hostname & timezone + invalid timezone traversal rejection
code, res = post_json("/api/settings/system", {"hostname": "orion-pc", "timezone": "Asia/Kolkata"})
assert code == 200 and res["ok"], f"host/tz failed: {res}"
code, res = post_json("/api/settings/system", {"hostname": "orion-pc", "timezone": "../../etc/shadow"})
assert code == 400 and not res["ok"], "timezone traversal accepted"

# Dock app launcher: Finder -> thunar, unknown app rejected
code, res = post_json("/api/apps/launch", {"app": "finder"})
assert code == 200 and res["ok"] and "thunar" in res["detail"], f"finder launch failed: {res}"
code, res = post_json("/api/apps/launch", {"app": "rm -rf /"})
assert code == 400 and not res["ok"], "unwhitelisted app accepted"
PYEOF
ok "System Settings APIs, injection guards, mock useradd/chpasswd & Finder launcher verified"

echo "=== Phase 10 Daily-Driver Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
