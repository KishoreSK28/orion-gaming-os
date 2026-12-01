#!/usr/bin/env bash
#
# orion-gamemode.sh — Zero-Lag Performance & Process-Cap Controller for ORION
#
# Usage:
#   orion-gamemode.sh status          # Show CPU governor, GPU, RAM & top processes
#   sudo orion-gamemode.sh on         # Switch CPU to performance + apply gaming sysctl
#   sudo orion-gamemode.sh off        # Restore powersave governor
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OS_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SYSCTL_CONF="$OS_DIR/config/99-orion-gaming.conf"
[ -f /etc/sysctl.d/99-orion-gaming.conf ] && SYSCTL_CONF="/etc/sysctl.d/99-orion-gaming.conf"

CMD="${1:-status}"

set_governor() {
    local gov="$1"
    local count=0
    for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
        [ -w "$f" ] || continue
        echo "$gov" > "$f"
        count=$((count + 1))
    done
    if [ "$count" -gt 0 ]; then
        echo "[orion-gamemode] Set $count CPU cores -> $gov"
    else
        echo "[orion-gamemode] WARN: Need root (sudo) to switch CPU governor -> $gov"
    fi
}

case "$CMD" in
    status)
        GOV="$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo unknown)"
        MAP="$(cat /proc/sys/vm/max_map_count 2>/dev/null || echo unknown)"
        PROCS="$(ps -e --no-headers | wc -l)"
        echo "=== ORION Game Mode Status ==="
        echo "CPU Governor:     $GOV"
        echo "vm.max_map_count: $MAP"
        echo "Total Processes:  $PROCS"
        echo "GPUs:"
        lspci 2>/dev/null | grep -iE 'vga|3d|display' | sed 's/^/  /' || echo "  (lspci unavailable)"
        ;;
    on)
        set_governor performance
        if [ -w /proc/sys/vm/max_map_count ]; then
            sysctl -q -p "$SYSCTL_CONF" 2>/dev/null || true
            echo "[orion-gamemode] Applied gaming sysctl ($SYSCTL_CONF)"
        fi
        echo "[orion-gamemode] Performance mode ACTIVE"
        ;;
    off)
        set_governor powersave
        echo "[orion-gamemode] Restored powersave mode"
        ;;
    *)
        echo "Usage: $0 {status|on|off}"
        exit 2
        ;;
esac
