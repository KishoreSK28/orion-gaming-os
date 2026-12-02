#!/usr/bin/env bash
#
# orion-session.sh — Launch ORION Liquid-Glass Desktop Shell inside Wayland
#
# Logs full startup diagnostics (XDG_RUNTIME_DIR, WAYLAND_DISPLAY, WLR_RENDERER,
# DRM devices, hub readiness, browser/shell exit status) to /var/log/orion/orion-session.log
# (or /tmp/orion-session.log) and systemd-cat so graphical startup is never silent.
#

set -uo pipefail

HUB_BIN="${ORION_HUB_BIN:-/usr/bin/orion-hub}"
HUB_HOST="${ORION_HUB_HOST:-127.0.0.1}"
HUB_PORT="${ORION_HUB_PORT:-7777}"
HUB_URL="http://${HUB_HOST}:${HUB_PORT}"

# Ensure XDG_RUNTIME_DIR exists with strict 0700 permissions
if [ -z "${XDG_RUNTIME_DIR:-}" ]; then
    export XDG_RUNTIME_DIR="/run/user/$(id -u)"
fi
mkdir -p "$XDG_RUNTIME_DIR" 2>/dev/null || true
chmod 700 "$XDG_RUNTIME_DIR" 2>/dev/null || true

# Select writable session log path
LOG_FILE="/var/log/orion/orion-session.log"
if ! (mkdir -p /var/log/orion 2>/dev/null && touch "$LOG_FILE" 2>/dev/null); then
    LOG_FILE="/tmp/orion-session.log"
fi

log() {
    local msg="[orion-session $(date '+%H:%M:%S')] $*"
    echo "$msg" >> "$LOG_FILE" 2>/dev/null || true
    if command -v systemd-cat >/dev/null 2>&1; then
        echo "$msg" | systemd-cat -t orion-session 2>/dev/null || true
    fi
    echo "$msg"
}

log "Starting ORION session (user=$(id -un) uid=$(id -u))"
log "ENV: XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-unset} WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-unset} WLR_RENDERER=${WLR_RENDERER:-auto} LIBGL_ALWAYS_SOFTWARE=${LIBGL_ALWAYS_SOFTWARE:-0}"
log "DRM: $(ls -la /dev/dri 2>&1 | tr '\n' ' ')"

# Optional compositor launcher mode (used by tty1 autologin)
if [ "${1:-}" = "--launch-compositor" ]; then
    export XDG_SESSION_TYPE=wayland
    export XDG_CURRENT_DESKTOP=wayfire
    export LIBSEAT_BACKEND=logind
    export WLR_NO_HARDWARE_CURSORS=1
    export WLR_LIBINPUT_NO_DEVICES=1
    export MOZ_ENABLE_WAYLAND=1

    WF_CFG="/etc/orion/wayfire.ini"
    IS_VM_OR_SW=0

    # Detect virtio-gpu (PCI vendor 0x1af4) or llvmpipe software rendering
    if [ -r /sys/class/drm/card0/device/vendor ]; then
        DRM_VENDOR="$(cat /sys/class/drm/card0/device/vendor 2>/dev/null || true)"
        if [ "$DRM_VENDOR" = "0x1af4" ]; then
            IS_VM_OR_SW=1
        fi
    fi
    if command -v eglinfo >/dev/null 2>&1 && eglinfo 2>/dev/null | grep -qi "llvmpipe"; then
        IS_VM_OR_SW=1
    elif command -v glxinfo >/dev/null 2>&1 && glxinfo 2>/dev/null | grep -qi "llvmpipe"; then
        IS_VM_OR_SW=1
    fi

    if [ "$IS_VM_OR_SW" -eq 1 ] && [ -f /etc/orion/wayfire-vm.ini ]; then
        WF_CFG="/etc/orion/wayfire-vm.ini"
        export WLR_RENDERER=gles2
        export WLR_RENDERER_ALLOW_SOFTWARE=1
        export WLR_DRM_NO_ATOMIC=1
        log "Detected QEMU virtio-gpu / llvmpipe -> using VM-safe config $WF_CFG (WLR_DRM_NO_ATOMIC=1)"
    else
        log "Detected bare-metal GPU -> using full Kawase glass config $WF_CFG"
    fi

    WF_LOG="/var/log/orion/wayfire.log"
    [ -w /var/log/orion ] || WF_LOG="/tmp/wayfire.log"

    log "Launching Wayfire ($WF_CFG), logging to $WF_LOG"
    /usr/bin/wayfire -c "$WF_CFG" > "$WF_LOG" 2>&1
    WF_RC=$?

    # Retry once with explicit LIBGL_ALWAYS_SOFTWARE=1 if VirGL EGL failed
    if [ "$WF_RC" -ne 0 ] && [ "${LIBGL_ALWAYS_SOFTWARE:-0}" != "1" ]; then
        log "Wayfire exited ($WF_RC); retrying with LIBGL_ALWAYS_SOFTWARE=1 + $WF_CFG"
        LIBGL_ALWAYS_SOFTWARE=1 WLR_RENDERER=gles2 WLR_RENDERER_ALLOW_SOFTWARE=1 WLR_DRM_NO_ATOMIC=1 \
            /usr/bin/wayfire -c /etc/orion/wayfire-vm.ini >> "$WF_LOG" 2>&1
        WF_RC=$?
    fi

    if [ "$WF_RC" -ne 0 ]; then
        clear 2>/dev/null || true
        echo "=============================================================="
        echo "  ORION Desktop Compositor Failed to Start (exit code $WF_RC)"
        echo "=============================================================="
        echo "--- Errors from $WF_LOG ---"
        grep -E "EE|WW|Failed|error|Fatal" "$WF_LOG" 2>/dev/null | head -n 30 || tail -n 25 "$WF_LOG" 2>/dev/null || true
        echo "--------------------------------------------------------------"
        echo "Logs: $WF_LOG  and  $LOG_FILE"
        echo "Dropping to interactive diagnostic shell on tty1..."
        exec /bin/bash -i
    fi
    exit 0
fi

if [ ! -x "$HUB_BIN" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    HUB_BIN="$(cd "$SCRIPT_DIR/.." && pwd)/hub/orion-hub.py"
fi

# Start PipeWire audio if available and not already running
if command -v pipewire >/dev/null 2>&1 && ! pgrep -x pipewire >/dev/null 2>&1; then
    log "Launching PipeWire audio daemon"
    pipewire >> "$LOG_FILE" 2>&1 &
fi

# Start ORION Glass Shell backend
log "Launching orion-hub backend: $HUB_BIN serve --host $HUB_HOST --port $HUB_PORT"
python3 "$HUB_BIN" serve --host "$HUB_HOST" --port "$HUB_PORT" >> "$LOG_FILE" 2>&1 &
HUB_PID=$!
trap 'kill "$HUB_PID" 2>/dev/null || true' EXIT

# Wait up to 8s for HTTP server readiness
HUB_READY=0
for _ in $(seq 1 80); do
    if python3 -c "import urllib.request; urllib.request.urlopen('$HUB_URL/api/games', timeout=0.5)" >/dev/null 2>&1; then
        HUB_READY=1
        break
    fi
    sleep 0.1
done

if [ "$HUB_READY" -eq 1 ]; then
    log "orion-hub ready at $HUB_URL (pid=$HUB_PID)"
else
    log "ERROR: orion-hub failed to respond at $HUB_URL (pid=$HUB_PID)"
fi

# Launch fullscreen Liquid Glass UI / First-Boot OOBE Setup
if command -v chromium >/dev/null 2>&1; then
    log "Launching Chromium Wayland kiosk -> $HUB_URL"
    chromium \
        --kiosk \
        --app="$HUB_URL" \
        --enable-features=UseOzonePlatform \
        --ozone-platform=wayland \
        --disable-gpu-sandbox \
        --no-sandbox \
        --no-first-run \
        --disable-infobars >> "$LOG_FILE" 2>&1
    RC=$?
    log "Chromium exited with status=$RC"
elif command -v firefox-esr >/dev/null 2>&1; then
    log "Launching Firefox ESR Wayland kiosk -> $HUB_URL"
    MOZ_ENABLE_WAYLAND=1 firefox-esr --kiosk "$HUB_URL" >> "$LOG_FILE" 2>&1
    RC=$?
    log "Firefox ESR exited with status=$RC"
elif command -v firefox >/dev/null 2>&1; then
    log "Launching Firefox Wayland kiosk -> $HUB_URL"
    MOZ_ENABLE_WAYLAND=1 firefox --kiosk "$HUB_URL" >> "$LOG_FILE" 2>&1
    RC=$?
    log "Firefox exited with status=$RC"
elif [ -x /usr/bin/orion-shell ]; then
    log "Launching native C/Wayland orion-shell"
    /usr/bin/orion-shell >> "$LOG_FILE" 2>&1
    RC=$?
    log "orion-shell exited with status=$RC"
else
    log "No graphical browser or orion-shell found; keeping orion-hub alive at $HUB_URL"
    wait "$HUB_PID"
fi
