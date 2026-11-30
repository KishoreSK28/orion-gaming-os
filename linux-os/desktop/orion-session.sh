#!/usr/bin/env bash
#
# orion-session.sh — Launch ORION Glass Desktop Shell inside Wayland / Gamescope
#

set -euo pipefail

HUB_BIN="${ORION_HUB_BIN:-/usr/bin/orion-hub}"
HUB_HOST="${ORION_HUB_HOST:-127.0.0.1}"
HUB_PORT="${ORION_HUB_PORT:-7777}"
HUB_URL="http://${HUB_HOST}:${HUB_PORT}"

if [ ! -x "$HUB_BIN" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    HUB_BIN="$(cd "$SCRIPT_DIR/.." && pwd)/hub/orion-hub.py"
fi

# Start PipeWire audio if available and not already running
if command -v pipewire >/dev/null 2>&1 && ! pgrep -x pipewire >/dev/null 2>&1; then
    pipewire &
fi

# Start ORION Glass Shell backend
python3 "$HUB_BIN" serve --host "$HUB_HOST" --port "$HUB_PORT" &
HUB_PID=$!
trap 'kill "$HUB_PID" 2>/dev/null || true' EXIT

# Wait up to 5s for HTTP server
for _ in $(seq 1 50); do
    if python3 -c "import urllib.request; urllib.request.urlopen('$HUB_URL/api/games', timeout=0.5)" >/dev/null 2>&1; then
        break
    fi
    sleep 0.1
done

# Open fullscreen glass UI in Chromium (preferred) or Firefox
if command -v chromium >/dev/null 2>&1; then
    exec chromium \
        --kiosk \
        --app="$HUB_URL" \
        --enable-features=UseOzonePlatform \
        --ozone-platform-hint=auto \
        --no-first-run \
        --disable-infobars
elif command -v firefox >/dev/null 2>&1; then
    exec firefox --kiosk "$HUB_URL"
else
    echo "ORION Glass Shell running at $HUB_URL (no browser found for kiosk mode)."
    wait "$HUB_PID"
fi
