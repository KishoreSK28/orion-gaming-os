#!/usr/bin/env bash
#
# test_game_hub.sh — Automated tests for Phase 5 Optional ORION Game Hub
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
HUB="$OS_DIR/hub/orion-hub.py"

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

DB="$TMPDIR/library.json"
export ORION_HUB_SAVES="$TMPDIR/saves"

PASS=0
FAIL=0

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

echo "=== Phase 5 — ORION Game Hub Automated Tests ==="

mkdir -p "$TMPDIR/games" "$TMPDIR/steamapps"

# Build a real native ELF game
cat > "$TMPDIR/games/hub_demo.c" <<'EOF'
#include <stdio.h>
int main(void) { puts("ORION_HUB_LAUNCH_OK"); return 0; }
EOF
gcc -O2 -o "$TMPDIR/games/hub_demo" "$TMPDIR/games/hub_demo.c"

# Synthetic Windows .exe, PS3 .pkg, PS4 .pkg, NES homebrew
printf 'MZ\x90\x00\x03\x00\x00\x00'         > "$TMPDIR/games/win_game.exe"
printf '\x7fPKG\x00\x00\x00\x01'            > "$TMPDIR/games/ps3_homebrew.pkg"
printf '\x7fCNT\x00\x00\x00\x01'            > "$TMPDIR/games/ps4_homebrew.pkg"
printf 'NES\x1a\x02\x01\x00\x00'            > "$TMPDIR/games/retro_demo.nes"

# Mock Steam appmanifest
cat > "$TMPDIR/steamapps/appmanifest_620.acf" <<'EOF'
"AppState"
{
	"appid"		"620"
	"name"		"Portal 2"
}
EOF

# 1. Explicit directory scan
scan_out="$(python3 "$HUB" --db "$DB" scan "$TMPDIR/games")"
assert_contains "scan detects all 5 local binaries" "$scan_out" "scanned=5"

# 2. Explicit Steam import
steam_out="$(python3 "$HUB" --db "$DB" import-steam "$TMPDIR/steamapps")"
assert_contains "import-steam imports Portal 2" "$steam_out" "imported_steam=1"

# 3. Unified library list
list_out="$(python3 "$HUB" --db "$DB" list)"
assert_contains "library lists native ELF" "$list_out" "linux-elf"
assert_contains "library lists Windows .exe" "$list_out" "windows-pe"
assert_contains "library lists PS3 .pkg" "$list_out" "ps3-pkg"
assert_contains "library lists PS4 .pkg" "$list_out" "ps4-pkg"
assert_contains "library lists NES homebrew" "$list_out" "retro-nes"
assert_contains "library lists Steam game" "$list_out" "Portal 2"

# 4. Per-game permission toggles (net on -> untrusted forces net off)
EXE_ID="$(echo "$list_out" | awk '/win_game/{print $1; exit}')"
p1="$(python3 "$HUB" --db "$DB" perms "$EXE_ID" --allow-net on)"
assert_contains "perms enables network on drm-free game" "$p1" "net=on"

p2="$(python3 "$HUB" --db "$DB" perms "$EXE_ID" --trust untrusted)"
assert_contains "marking untrusted forces net=off" "$p2" "trust=untrusted net=off"

# 5. Untrusted binary displays security warning on launch
warn_launch="$(python3 "$HUB" --db "$DB" launch "$EXE_ID" --dry-run 2>&1)"
assert_contains "untrusted launch prints security warning" "$warn_launch" "SECURITY WARNING"
assert_contains "untrusted launch dispatches via orion-sandbox" "$warn_launch" "orion-sandbox"

# 6. Live end-to-end native ELF execution through orion-hub -> orion-run -> orion-sandbox
ELF_ID="$(echo "$list_out" | awk '/hub_demo/{print $1; exit}')"
live_out="$(python3 "$HUB" --db "$DB" launch "$ELF_ID" 2>/dev/null)"
assert_contains "end-to-end hub launch runs native ELF inside sandbox" "$live_out" "ORION_HUB_LAUNCH_OK"

echo
echo "=== Summary: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
